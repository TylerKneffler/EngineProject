#include "Editor/State/EditorViewState.h"
#include "Core/Rendering/RenderSystem.h"
#include "Core/Rendering/SceneRenderer.h"
#include "pch.h"
#include "Editor/Core/View/Views/AssetDocumentView.h"
#include "Editor/Core/Paint/BrushPreview.h"
#include "Editor/State/EditorState.h"
#include "Editor/UI/IEditorUi.h"
#include "Editor/Core/View/Views/Scene/SceneCameraController.h"
#include "Editor/Core/View/Views/SceneView.h"
#include "Editor/Core/View/Views/AnimationView.h"
#include "Editor/Core/View/EditorViewportSettings.h"
#include "Core/Scene/Scene.h"
#include "Core/Scene/Object.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Lighting/Light.h"
#include "Core/Components/Lighting/LightProbe.h"
#include "Core/Components/Lighting/ReflectionProbe.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Components/Terrain/Objects/TerrainObjectLayer.h"
#include "Core/Prefab/PrefabAsset.h"
#include "Core/Serialization/SceneSerializer.h"
#include "imgui.h"
#include "Editor/State/EditorStateDocuments.h"
#include "Core/Renderers/IEditorRenderer.h"
#include <cfloat>
#include <string_view>

namespace Engine::Editor
{
namespace
{
std::string ToolbarIconLabel(ImWchar codepoint, const char* glyph,
    const char* suffix, const char* id, const char* fallback)
{
    std::string label = ImGui::GetFont()->IsGlyphInFont(codepoint)
        ? std::string(glyph) + suffix : fallback;
    label += "##";
    label += id;
    return label;
}

bool ToolbarIconButton(ImWchar codepoint, const char* glyph,
    const char* suffix, const char* id, const char* fallback,
    const char* tooltip)
{
    constexpr float iconSize = 13.f;
    ImFont* font = ImGui::GetFont();
    const bool hasIcon = font->IsGlyphInFont(codepoint);
    const ImVec2 iconExtent = hasIcon
        ? font->CalcTextSizeA(iconSize, FLT_MAX, 0.f, glyph)
        : ImGui::CalcTextSize(fallback);
    const ImVec2 suffixExtent = hasIcon && suffix[0]
        ? ImGui::CalcTextSize(suffix) : ImVec2{};
    const float contentWidth = iconExtent.x + suffixExtent.x;
    const float width = std::max(28.f, contentWidth +
        ImGui::GetStyle().FramePadding.x * 2.f);
    const std::string buttonId = std::string("##") + id;
    const bool clicked = ImGui::Button(buttonId.c_str(), {width, 20.f});
    const ImVec2 minimum = ImGui::GetItemRectMin();
    const ImVec2 maximum = ImGui::GetItemRectMax();
    const float x = minimum.x + (maximum.x - minimum.x - contentWidth) * .5f;
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
    if (hasIcon)
    {
        drawList->AddText(font, iconSize,
            {x, minimum.y + (maximum.y - minimum.y - iconExtent.y) * .5f},
            color, glyph);
        if (suffix[0])
            drawList->AddText(
                {x + iconExtent.x,
                 minimum.y + (maximum.y - minimum.y - suffixExtent.y) * .5f},
                color, suffix);
    }
    else
        drawList->AddText(
            {x, minimum.y + (maximum.y - minimum.y - iconExtent.y) * .5f},
            color, fallback);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", tooltip);
    return clicked;
}

float ToolbarButtonWidth(const char* label)
{
    return std::max(28.f, ImGui::CalcTextSize(label, nullptr, true).x +
        ImGui::GetStyle().FramePadding.x * 2.f);
}

// Draw these directly so transform tools have recognizable icons even when
// the optional system icon font is unavailable.
bool TransformIconButton(const char* id, EditorTransformTool tool,
    bool selected, const char* tooltip)
{
    if (selected)
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{.18f, .38f, .68f, 1.f});
    const bool clicked = ImGui::Button(id, {28.f, 20.f});
    if (selected) ImGui::PopStyleColor();
    const ImVec2 minimum = ImGui::GetItemRectMin();
    const ImVec2 maximum = ImGui::GetItemRectMax();
    const ImVec2 center{(minimum.x + maximum.x) * .5f,
        (minimum.y + maximum.y) * .5f};
    auto* draw = ImGui::GetWindowDrawList();
    const ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
    const auto point = [&](float x, float y)
    { return ImVec2{center.x + x, center.y + y}; };
    if (tool == EditorTransformTool::Translate)
    {
        draw->AddLine(point(-6.f, 0.f), point(6.f, 0.f), color, 1.5f);
        draw->AddLine(point(0.f, -6.f), point(0.f, 6.f), color, 1.5f);
        draw->AddTriangleFilled(point(8.f, 0.f), point(4.f, -3.f), point(4.f, 3.f), color);
        draw->AddTriangleFilled(point(-8.f, 0.f), point(-4.f, -3.f), point(-4.f, 3.f), color);
        draw->AddTriangleFilled(point(0.f, -8.f), point(-3.f, -4.f), point(3.f, -4.f), color);
        draw->AddTriangleFilled(point(0.f, 8.f), point(-3.f, 4.f), point(3.f, 4.f), color);
    }
    else if (tool == EditorTransformTool::Rotate)
    {
        draw->AddCircle(center, 6.f, color, 24, 1.5f);
        draw->AddTriangleFilled(point(7.f, -1.f), point(2.f, -5.f), point(8.f, -6.f), color);
    }
    else if (tool == EditorTransformTool::Scale)
    {
        draw->AddLine(point(-5.f, 5.f), point(5.f, -5.f), color, 1.5f);
        draw->AddRectFilled(point(-7.f, 3.f), point(-3.f, 7.f), color);
        draw->AddRectFilled(point(3.f, -7.f), point(7.f, -3.f), color);
    }
    else
    {
        draw->AddRect(point(-4.f, -1.f), point(4.f, 7.f), color, 3.f, 0, 1.5f);
        for (int finger = 0; finger < 4; ++finger)
        {
            const float x = -4.f + finger * 2.5f;
            draw->AddLine(point(x, 1.f), point(x, finger == 0 || finger == 3 ? -5.f : -7.f), color, 1.5f);
        }
        draw->AddLine(point(-4.f, 4.f), point(-7.f, 0.f), color, 1.5f);
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", tooltip);
    return clicked;
}

enum class ViewIcon { Bones, Grid, Overlays, Ui, Viewpoints, Decal };

bool ViewIconButton(const char* id, ViewIcon icon, bool active,
    const char* tooltip)
{
    if (active)
    {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{.18f, .38f, .68f, 1.f});
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4{.24f, .46f, .75f, 1.f});
    }
    const bool clicked = ImGui::Button(id, {28.f, 20.f});
    if (active) ImGui::PopStyleColor(2);
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 center{min.x + 14.f, min.y + 10.f};
    const auto point = [&](float x, float y)
    { return ImVec2{center.x + x, center.y + y}; };
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
    switch (icon)
    {
    case ViewIcon::Bones:
        draw->AddLine(point(-5.f, 4.f), point(5.f, -4.f), color, 2.f);
        draw->AddCircleFilled(point(-6.f, 5.f), 2.f, color);
        draw->AddCircleFilled(point(6.f, -5.f), 2.f, color);
        break;
    case ViewIcon::Grid:
        for (int offset = -1; offset <= 1; ++offset)
        {
            draw->AddLine(point(-7.f, offset * 5.f),
                point(7.f, offset * 5.f), color, 1.f);
            draw->AddLine(point(offset * 7.f, -5.f),
                point(offset * 7.f, 5.f), color, 1.f);
        }
        break;
    case ViewIcon::Overlays:
        draw->AddCircle(center, 5.f, color, 16, 1.5f);
        draw->AddLine(point(-8.f, 0.f), point(-5.f, 0.f), color, 1.5f);
        draw->AddLine(point(5.f, 0.f), point(8.f, 0.f), color, 1.5f);
        draw->AddLine(point(0.f, -8.f), point(0.f, -5.f), color, 1.5f);
        draw->AddLine(point(0.f, 5.f), point(0.f, 8.f), color, 1.5f);
        break;
    case ViewIcon::Ui:
        draw->AddRect(point(-7.f, -5.f), point(7.f, 5.f), color, 1.f, 0, 1.3f);
        draw->AddLine(point(-7.f, -2.f), point(7.f, -2.f), color);
        draw->AddRectFilled(point(-4.f, 0.f), point(-1.f, 3.f), color);
        break;
    case ViewIcon::Viewpoints:
        draw->AddRect(point(-8.f, -4.f), point(2.f, 4.f), color, 1.f, 0, 1.4f);
        draw->AddTriangleFilled(point(2.f, 0.f), point(8.f, -4.f), point(8.f, 4.f), color);
        break;
    case ViewIcon::Decal:
        // A picture on a surface, with a peeling corner.
        draw->AddLine(point(-6.f, -6.f), point(6.f, -6.f), color, 1.4f);
        draw->AddLine(point(-6.f, -6.f), point(-6.f, 6.f), color, 1.4f);
        draw->AddLine(point(-6.f, 6.f), point(1.f, 6.f), color, 1.4f);
        draw->AddLine(point(6.f, -6.f), point(6.f, 1.f), color, 1.4f);
        draw->AddTriangleFilled(point(1.f, 6.f), point(1.f, 1.f), point(6.f, 1.f), color);
        draw->AddCircleFilled(point(-2.f, -2.f), 2.f, color);
        break;
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", tooltip);
    return clicked;
}

// Scene cameras double as saved viewpoints (e.g. the landscape demo's
// "Vista"): an inactive Camera object holds a pose without driving the Game
// view. The Scene View can jump to any of them, and the selected camera can
// take the current Scene View pose to author one.
void DrawViewpointMenu(Engine::Scene::Scene& scene, Engine::Core::Object* selected)
{
    auto* editorCamera = scene.editorCamera.GetComponent<Engine::Components::Camera>();
    const Engine::Components::Camera* gameCamera = scene.FindGameCamera();
    ImGui::TextDisabled("Move the Scene View to");
    bool any = false;
    for (const auto& object : scene.GetObjects())
    {
        const auto* camera = object ? object->GetComponent<Engine::Components::Camera>() : nullptr;
        if (!camera || !editorCamera)
            continue;
        any = true;
        ImGui::PushID(object.get());
        const char* role = camera == gameCamera ? "game camera"
            : camera->active ? "active" : "viewpoint";
        if (ImGui::MenuItem(object->name.c_str(), role))
            SceneCameraController::MoveToViewpoint(scene, *camera);
        if (ImGui::IsItemHovered())
        {
            const glm::dvec3 eye = camera->GetWorldPose().eye;
            ImGui::SetTooltip("Eye %.1f, %.1f, %.1f\nInactive cameras are viewpoints: they keep a "
                "pose without driving the Game view. Captures use one with --viewpoint \"%s\".",
                eye.x, eye.y, eye.z, object->name.c_str());
        }
        ImGui::PopID();
    }
    if (!any)
        ImGui::TextDisabled("No cameras in this scene");
    ImGui::Separator();
    auto* selectedCamera = selected ? selected->GetComponent<Engine::Components::Camera>() : nullptr;
    const std::string setLabel = selectedCamera
        ? "Set \"" + selected->name + "\" from Scene View" : std::string("Set selected camera from Scene View");
    if (ImGui::MenuItem(setLabel.c_str(), nullptr, false, selectedCamera && editorCamera))
        selectedCamera->SetWorldPose(editorCamera->GetWorldPose());
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Moves the selected camera object to the Scene View's eye and aims it "
            "the same way. Add an inactive Camera object to save a new viewpoint.");
}

void DrawViewOverlayOptions(Engine::Scene::Scene& scene, Engine::Core::Object* selected)
{
    ImGui::TextDisabled("Scene View visuals");
    const auto visualOption = [](const char* label, bool visible,
        void (*setVisible)(bool))
    {
        if (ImGui::MenuItem(label, nullptr, visible)) setVisible(!visible);
    };
    visualOption("Character controls", EditorViewportSettings::AreControlRigsVisible(),
        EditorViewportSettings::SetControlRigsVisible);
    visualOption("Colliders", EditorViewportSettings::AreCollidersVisible(),
        EditorViewportSettings::SetCollidersVisible);
    visualOption("Mesh normals", EditorViewportSettings::AreMeshNormalsVisible(),
        EditorViewportSettings::SetMeshNormalsVisible);
    visualOption("All object bounds", EditorViewportSettings::AreBoundsVisible(),
        EditorViewportSettings::SetBoundsVisible);
    visualOption("All light volumes", EditorViewportSettings::AreLightVolumesVisible(),
        EditorViewportSettings::SetLightVolumesVisible);
    visualOption("All camera frustums", EditorViewportSettings::AreCameraFrustumsVisible(),
        EditorViewportSettings::SetCameraFrustumsVisible);
    visualOption("Show impostors (borders)", EditorViewportSettings::AreImpostorBordersVisible(),
        EditorViewportSettings::SetImpostorBordersVisible);
    ImGui::SetItemTooltip("A blue outline round everything drawn as an impostor, in the Game View too.");
    visualOption("Game performance", EditorViewportSettings::IsGamePerformanceOn(),
        EditorViewportSettings::SetGamePerformance);
    ImGui::SetItemTooltip("Draw as the game camera does: far trees and impostors past the loaded terrain cells, "
        "and nothing that is hidden behind something else. Off: only the loaded cells' objects, all of them.");
    ImGui::Separator();
    float flyStep = EditorViewportSettings::GetFlyStep();
    ImGui::SetNextItemWidth(90.f);
    if (ImGui::DragFloat("Fly step (m)", &flyStep, .05f, .001f, 1000.f, "%.3f"))
        EditorViewportSettings::SetFlyStep(flyStep);
    ImGui::SetItemTooltip("How far the camera moves for each step of the wheel with Alt held");
    ImGui::Separator();
    if (!selected)
        ImGui::TextDisabled("Select an object to edit its visual controls.");
    else
    {
        ImGui::TextDisabled("Visual controls: %s", selected->name.c_str());
        ImGui::Separator();
        const auto overlayItem = [&](const char* label, uint8_t flag)
        {
            if (ImGui::MenuItem(label, nullptr,
                (Engine::Editor::EditorViewState::OverlaysOf(selected) & flag) != 0))
                *Engine::Editor::EditorViewState::MutableOverlays(selected) ^= flag;
        };
        overlayItem("Position arrows", Engine::Editor::EditorViewState::PositionOverlay);
        overlayItem("Rotation ellipses", Engine::Editor::EditorViewState::RotationOverlay);
        overlayItem("Scale handles", Engine::Editor::EditorViewState::ScaleOverlay);
        if (selected->GetComponent<Engine::Components::Skeleton>())
        {
            ImGui::Separator();
            overlayItem("Bones", Engine::Editor::EditorViewState::BoneOverlay);
            overlayItem("Skeleton joints", Engine::Editor::EditorViewState::SkeletonOverlay);
            if (!Engine::Editor::EditorViewState::For(scene).bonesVisible)
                ImGui::TextDisabled("Turn on the Scene View's bones to see these.");
        }
        if (selected->GetComponent<Engine::Components::Mesh>() ||
            selected->GetComponent<Engine::Components::Sprite>() ||
            selected->GetComponent<Engine::Components::LightProbeGroup>() ||
            selected->GetComponent<Engine::Components::ReflectionProbe>())
            overlayItem("Object bounds", Engine::Editor::EditorViewState::BoundsOverlay);
        if (selected->GetComponent<Engine::Components::Light>())
            overlayItem("Light range or cone", Engine::Editor::EditorViewState::LightVolumeOverlay);
        if (selected->GetComponent<Engine::Components::Camera>())
            overlayItem("Camera frustum", Engine::Editor::EditorViewState::CameraFrustumOverlay);
    }
}

void DrawSnapSteps(EditorViewportSettings::Snap& snap)
{
    ImGui::SetNextItemWidth(90.f);
    ImGui::DragFloat("Move (m)", &snap.move, .01f, .001f, 1000.f, "%.3f");
    ImGui::SetNextItemWidth(90.f);
    ImGui::DragFloat("Rotate (degrees)", &snap.rotate, .5f, .1f, 180.f, "%.1f");
    ImGui::SetNextItemWidth(90.f);
    ImGui::DragFloat("Scale", &snap.scale, .01f, .001f, 100.f, "%.3f");
}

const char* RenderModeHelp(int mode)
{
    using Mode = Engine::Model::SceneRenderMode;
    if (mode == static_cast<int>(Mode::Triangles))
        return "Triangles view: every triangle gets its own colour, distinct from its neighbours. "
            "Fine confetti = dense geometry; large patches = few, large triangles";
    if (mode == static_cast<int>(Mode::Buildings))
        return "Buildings view: a building's own parts blue, its far mesh green, far stand-in boxes yellow, "
            "far skyline boxes magenta, blockout boxes drawn near red. Two colours on one facade = drawn twice";
    if (mode == static_cast<int>(Mode::Coverage))
        return "Coverage view: terrain is red, everything on it (grass, shrubs, trees) is green. "
            "Red showing through dense foliage is bare ground";
    if (mode == static_cast<int>(Mode::Detail))
        return "Detail view: red = full LOD and full texture resolution on screen; "
            "blue = low LOD band or blurred texture (fewer than 1 texel per 8 pixels)";
    return nullptr;
}

void DrawPerformanceHeatLegend(Engine::Scene::Scene& scene)
{
    // Legend swatch matching Object.hlsl's cold-to-hot heat ramp; hover
    // lists the draws that cost the most in the last rendered frame.
    const ImVec2 size(56.f, ImGui::GetFrameHeight());
    const ImVec2 minimum = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##PerformanceHeatLegend", size);
    const ImU32 ramp[5]{
        IM_COL32(26, 51, 242, 255),   // blue   (cheapest)
        IM_COL32(13, 204, 242, 255),  // cyan
        IM_COL32(26, 217, 51, 255),   // green
        IM_COL32(255, 217, 13, 255),  // yellow
        IM_COL32(255, 20, 8, 255) };  // red    (most expensive)
    const float segmentWidth = size.x / 4.f;
    for (int segment = 0; segment < 4; ++segment)
    {
        const ImVec2 from(minimum.x + segmentWidth * segment, minimum.y);
        const ImVec2 to(from.x + segmentWidth, minimum.y + size.y);
        ImGui::GetWindowDrawList()->AddRectFilledMultiColor(from, to,
            ramp[segment], ramp[segment + 1], ramp[segment + 1], ramp[segment]);
    }
    if (ImGui::IsItemHovered())
    {
        const auto snapshot = Engine::Rendering::RenderSystem::For(scene).GetPerformanceHeatSnapshot();
        ImGui::BeginTooltip();
        ImGui::TextUnformatted("Performance view: blue = cheap, red = expensive");
        ImGui::TextDisabled("Relative to this view, log scale. CPU is measured draw");
        ImGui::TextDisabled("preparation; GPU is estimated from vertices, instances,");
        ImGui::TextDisabled("screen coverage, material features, lights and shadows.");
        ImGui::Separator();
        ImGui::Text("%u draws, ~%.2f ms total", snapshot.drawCount,
            snapshot.totalMicroseconds / 1000.f);
        if (!snapshot.hottest.empty() &&
            ImGui::BeginTable("##PerformanceHeatHottest", 4,
                ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg))
        {
            ImGui::TableSetupColumn("Object");
            ImGui::TableSetupColumn("Total us");
            ImGui::TableSetupColumn("CPU us");
            ImGui::TableSetupColumn("GPU est. us");
            ImGui::TableHeadersRow();
            for (const auto& entry : snapshot.hottest)
            {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(entry.name.c_str());
                ImGui::TableNextColumn();
                ImGui::Text("%.1f", entry.totalMicroseconds);
                ImGui::TableNextColumn();
                ImGui::Text("%.1f", entry.cpuMicroseconds);
                ImGui::TableNextColumn();
                ImGui::Text("%.1f", entry.gpuMicroseconds);
            }
            ImGui::EndTable();
        }
        ImGui::EndTooltip();
    }
}

// How many levels of detail the Scene View can show.
int CountObjectLods(const Engine::Scene::Scene& scene)
{
    int maximumObjectLods = 1;
    for (const auto& object : scene.GetObjects())
    {
        if (object)
            for (const auto* component : object->Components)
            {
                if (const auto* residentMesh = dynamic_cast<const Engine::Components::Mesh*>(component))
                    maximumObjectLods = std::max(maximumObjectLods,
                        static_cast<int>(std::min<size_t>(
                            residentMesh->GetResidentRuntimeLodCount(), 3)));
                if (const auto* layer = dynamic_cast<const Engine::Components::TerrainObjectLayer*>(component))
                    maximumObjectLods = std::max(maximumObjectLods,
                        static_cast<int>(std::min<size_t>(
                            layer->GetMaximumDefinedObjectLodCount(), 3)));
                if (maximumObjectLods >= 3) break;
            }
        if (maximumObjectLods >= 3) break;
    }
    return std::clamp(maximumObjectLods, 1,
        static_cast<int>(Engine::Components::TerrainObjectLayer::MaximumObjectLods));
}

const char* const EditModeNames[]{ "Object", "Mesh", "Skeleton", "Terrain" };
const char* const SkeletonSubmodeNames[]{ "Bones", "Weight Paint" };
const char* const MeshElementNames[]{ "Vertex", "Edge", "Face" };
const char* const SelectionToolNames[]{ "Click", "Box", "Lasso" };
constexpr EditorTransformTool TransformTools[]{ EditorTransformTool::Hand, EditorTransformTool::Translate,
    EditorTransformTool::Rotate, EditorTransformTool::Scale };
const char* const TransformToolNames[]{ "Hand", "Move", "Rotate", "Scale" };

struct ToolbarRow
{
    bool singleRow;
    bool* overflow;
    bool previous = false;

    bool Fits(float width) const
    {
        const ImGuiStyle& style = ImGui::GetStyle();
        const float right = ImGui::GetWindowPos().x +
            ImGui::GetWindowContentRegionMax().x;
        const float x = previous ? ImGui::GetItemRectMax().x +
            style.ItemSpacing.x : ImGui::GetCursorScreenPos().x;
        return x + width <= right;
    }

    bool Next(float width)
    {
        const ImGuiStyle& style = ImGui::GetStyle();
        const float right = ImGui::GetWindowPos().x +
            ImGui::GetWindowContentRegionMax().x;
        const float x = previous ? ImGui::GetItemRectMax().x +
            style.ItemSpacing.x : ImGui::GetCursorScreenPos().x;
        if (singleRow && !Fits(width) && overflow) *overflow = true;
        if (previous && (singleRow || x + width <= right))
            ImGui::SameLine();
        previous = true;
        return true;
    }
};
}

float EditorState::GetGlobalToolbarHeight() const
{
    return 36.f;
}

SceneView* EditorState::GetGlobalToolbarSceneView() const
{
    Engine::Scene::Scene* scene = GetActiveDocumentScene();
    if (!scene) return nullptr;
    if (!m_activeAnimationDocument) EditorViewportSettings::Apply(*scene);
    SceneView* view = nullptr;
    if (m_activeSceneAssetDocument)
        view = m_activeSceneAssetDocument->view;
    else if (m_prefabDocumentFocused)
        view = m_prefabSceneView;
    else
        for (const auto& panel : m_panels)
            if (auto* candidate = dynamic_cast<SceneView*>(panel.get());
                candidate && candidate->GetScene() == scene)
            { view = candidate; break; }
    return view && view->IsOpen() && view->UseGlobalToolbar ? view : nullptr;
}

bool EditorState::HasToolbarSection(ToolbarSection section) const
{
    if (m_gameViewFocused) return false;
    if (m_activeAnimationDocument)
        return section == ToolbarSection::Mode || section == ToolbarSection::Tools ||
            (section == ToolbarSection::View && m_toolbarVisibility.sceneDisplay);
    if (m_activeAssetDocument)
        return section == ToolbarSection::File ? m_toolbarVisibility.save :
            section == ToolbarSection::Edit ? m_toolbarVisibility.undoRedo :
            section == ToolbarSection::Paint && m_toolbarVisibility.paintTools &&
                m_activeAssetDocument->CanPaintImage();
    Engine::Scene::Scene* scene = GetActiveDocumentScene();
    if (!scene || !GetGlobalToolbarSceneView()) return false;
    const MeshEditSession& mesh = m_activeSceneAssetDocument
        ? m_activeSceneAssetDocument->meshEdit
        : m_prefabDocumentFocused ? m_editSessions->prefabMesh : m_editSessions->mainMesh;
    const SkeletonEditSession& skeleton = m_activeSceneAssetDocument
        ? m_activeSceneAssetDocument->skeletonEdit
        : m_prefabDocumentFocused ? m_editSessions->prefabSkeleton : m_editSessions->mainSkeleton;
    switch (section)
    {
    case ToolbarSection::File: return m_toolbarVisibility.save;
    case ToolbarSection::Edit: return m_toolbarVisibility.undoRedo;
    case ToolbarSection::Mode:
        return m_toolbarVisibility.editMode ||
            (m_toolbarVisibility.modeTools && (mesh.enabled || skeleton.enabled));
    case ToolbarSection::Tools:
        return m_toolbarVisibility.toolDetails &&
            !(skeleton.enabled && skeleton.submode == 1) &&
            (GetGlobalToolbarSceneView()->GetEditMode() == SceneEditMode::Terrain ||
                mesh.enabled || skeleton.enabled ||
                (m_activeSceneAssetDocument &&
                    (m_activeSceneAssetDocument->meshStage ||
                        m_activeSceneAssetDocument->objectStage)));
    case ToolbarSection::Paint:
        return m_toolbarVisibility.paintTools &&
            ((skeleton.enabled && skeleton.submode == 1) || mesh.enabled);
    case ToolbarSection::Transform: return m_toolbarVisibility.transformTools;
    case ToolbarSection::View: return m_toolbarVisibility.sceneDisplay;
    case ToolbarSection::Prefab:
    {
        Engine::Core::Object* selected = Engine::Editor::EditorViewState::For(*scene).selectedObject;
        Engine::Core::Object* root = selected
            ? selected->GetPrefabInstanceRoot() : nullptr;
        return m_toolbarVisibility.prefabActions && root && root->Prefab;
    }
    }
    return false;
}

float EditorState::GetToolbarSectionMinimumWidth(ToolbarSection section) const
{
    if (m_activeAnimationDocument)
        return section == ToolbarSection::Mode ? 190.f :
            section == ToolbarSection::Tools ? 285.f :
            section == ToolbarSection::View ? 62.f : 0.f;
    if (m_activeAssetDocument && section == ToolbarSection::Paint)
        return 190.f;
    float controlWidth = 0.f;
    switch (section)
    {
    case ToolbarSection::File:
    {
        const char* fallback = m_activeAssetDocument ? "Save Asset" :
            m_activeSceneAssetDocument && m_activeSceneAssetDocument->meshStage
                ? "Save Mesh" : m_prefabDocumentFocused ||
                (m_activeSceneAssetDocument && m_activeSceneAssetDocument->prefab)
                ? "Save Prefab" : "Save Scene";
        const std::string label = ToolbarIconLabel(0xE74E, u8"\uE74E", "",
            "MinimumSave", fallback);
        controlWidth = ToolbarButtonWidth(label.c_str());
        break;
    }
    case ToolbarSection::Edit:
    {
        const std::string undo = ToolbarIconLabel(0xE7A7, u8"\uE7A7", "",
            "MinimumUndo", "Undo");
        const std::string redo = ToolbarIconLabel(0xE7A6, u8"\uE7A6", "",
            "MinimumRedo", "Redo");
        controlWidth = ToolbarButtonWidth(undo.c_str()) +
            ImGui::GetStyle().ItemSpacing.x + ToolbarButtonWidth(redo.c_str());
        break;
    }
    case ToolbarSection::Mode: controlWidth = 105.f; break;
    case ToolbarSection::Paint:
    {
        const MeshEditSession& mesh = m_activeSceneAssetDocument
            ? m_activeSceneAssetDocument->meshEdit
            : m_prefabDocumentFocused ? m_editSessions->prefabMesh : m_editSessions->mainMesh;
        controlWidth = mesh.enabled ?
            ToolbarButtonWidth(mesh.vertexPaintMode ? "Leave Paint" :
                "Paint Mesh") + 85.f + ToolbarButtonWidth("Paint...") +
                2.f * ImGui::GetStyle().ItemSpacing.x :
            82.f + ImGui::GetStyle().ItemSpacing.x +
                ToolbarButtonWidth("Paint...");
        break;
    }
    case ToolbarSection::Tools:
    {
        if (auto* view = GetGlobalToolbarSceneView();
            view && view->GetEditMode() == SceneEditMode::Terrain)
        {
            controlWidth = 225.f;
            break;
        }
        const MeshEditSession& mesh = m_activeSceneAssetDocument
            ? m_activeSceneAssetDocument->meshEdit
            : m_prefabDocumentFocused ? m_editSessions->prefabMesh : m_editSessions->mainMesh;
        const SkeletonEditSession& skeleton = m_activeSceneAssetDocument
            ? m_activeSceneAssetDocument->skeletonEdit
            : m_prefabDocumentFocused ? m_editSessions->prefabSkeleton : m_editSessions->mainSkeleton;
        const char* first = skeleton.enabled
            ? (skeleton.submode == 0 ? "Bone..." : "Brush...")
            : mesh.enabled ? "Mesh Tools..."
            : m_activeSceneAssetDocument && m_activeSceneAssetDocument->meshStage
                ? "Vertex Attributes..."
                : "Hierarchy...";
        const std::string label = ToolbarIconLabel(0xE713, u8"\uE713",
            "", "MinimumTools", first);
        controlWidth = ToolbarButtonWidth(label.c_str());
        break;
    }
    case ToolbarSection::Transform:
        controlWidth = 5.f * 28.f + 48.f + 5.f * ImGui::GetStyle().ItemSpacing.x;
        break;
    case ToolbarSection::View:
        controlWidth = 28.f;
        break;
    case ToolbarSection::Prefab:
    {
        const std::string label = ToolbarIconLabel(0xE70F, u8"\uE70F", "",
            "MinimumPrefab", "Edit Prefab");
        controlWidth = ToolbarButtonWidth(label.c_str());
        break;
    }
    }
    // Seven pixels precede the child, and its handle and padding use 25 more.
    return controlWidth + 34.f;
}

float EditorState::GetToolbarSectionPreferredWidth(ToolbarSection section) const
{
    float width = GetToolbarSectionMinimumWidth(section);
    if (m_activeAnimationDocument)
        return section == ToolbarSection::Mode ? 230.f :
            section == ToolbarSection::Tools ? 600.f :
            section == ToolbarSection::View ? 62.f : 0.f;
    if (section == ToolbarSection::Tools)
        if (auto* view = GetGlobalToolbarSceneView();
            view && view->GetEditMode() == SceneEditMode::Terrain)
            return 525.f;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    if (section == ToolbarSection::File)
    {
        const std::string saveAll = ToolbarIconLabel(0xE74E, u8"\uE74E",
            " All", "PreferredSaveAll", "Save All");
        width += spacing + ToolbarButtonWidth(saveAll.c_str());
    }
    else if (section == ToolbarSection::View)
        width += 3.f * (28.f + spacing);
    else if (section == ToolbarSection::Mode && !m_activeAnimationDocument &&
        !m_activeAssetDocument && m_toolbarVisibility.modeTools)
    {
        const MeshEditSession& mesh = m_activeSceneAssetDocument
            ? m_activeSceneAssetDocument->meshEdit
            : m_prefabDocumentFocused ? m_editSessions->prefabMesh : m_editSessions->mainMesh;
        const SkeletonEditSession& skeleton = m_activeSceneAssetDocument
            ? m_activeSceneAssetDocument->skeletonEdit
            : m_prefabDocumentFocused ? m_editSessions->prefabSkeleton : m_editSessions->mainSkeleton;
        if (skeleton.enabled) width += 110.f + spacing;
        else if (mesh.enabled) width += 150.f + 2.f * spacing;
    }
    return width;
}

void EditorState::DrawToolbarTools(IEditorUi& ui, bool singleRow,
    bool* overflow)
{
    if (!m_toolbarVisibility.toolDetails || m_gameViewFocused ||
        m_activeAssetDocument) return;
    Engine::Scene::Scene* scene = GetActiveDocumentScene();
    if (!scene) return;

    ToolbarRow row{singleRow, overflow};
    if (auto* view = GetGlobalToolbarSceneView();
        view && view->GetEditMode() == SceneEditMode::Terrain)
    {
        view->DrawTerrainToolbar([&](float width) { return row.Next(width); });
        return;
    }
    const auto button = [&](const char* label)
    {
        const bool animation = std::string_view(label) == "Animation Editor";
        const bool bindPose = std::string_view(label) == "Bind Pose";
        const ImWchar codepoint = animation ? 0xE768 : bindPose ? 0xE74E : 0xE713;
        const char* glyph = animation ? u8"\uE768" : bindPose ? u8"\uE74E" : u8"\uE713";
        const std::string suffix = std::string(" ") + label;
        const std::string id = std::string("Tool-") + label;
        const std::string iconLabel = ToolbarIconLabel(codepoint, glyph,
            suffix.c_str(), id.c_str(), label);
        const bool compact = singleRow && ImGui::GetFont()->IsGlyphInFont(codepoint) &&
            !row.Fits(ToolbarButtonWidth(iconLabel.c_str())) && row.Fits(28.f);
        const char* shownSuffix = compact ? "" : suffix.c_str();
        const std::string shownLabel = ToolbarIconLabel(codepoint, glyph,
            shownSuffix, id.c_str(), label);
        return row.Next(ToolbarButtonWidth(shownLabel.c_str())) &&
            ToolbarIconButton(codepoint, glyph, shownSuffix, id.c_str(), label, label);
    };
    const auto iconButton = [&](ImWchar codepoint, const char* glyph,
        const char* suffix, const char* id, const char* fallback,
        const char* tooltip)
    {
        const std::string label = ToolbarIconLabel(codepoint, glyph,
            suffix, id, fallback);
        const bool compact = singleRow && ImGui::GetFont()->IsGlyphInFont(codepoint) &&
            !row.Fits(ToolbarButtonWidth(label.c_str())) && row.Fits(28.f);
        const char* shownSuffix = compact ? "" : suffix;
        const std::string shownLabel = ToolbarIconLabel(codepoint, glyph,
            shownSuffix, id, fallback);
        return row.Next(ToolbarButtonWidth(shownLabel.c_str())) &&
            ToolbarIconButton(codepoint, glyph, shownSuffix, id, fallback, tooltip);
    };
    MeshEditSession* mesh = ActiveMeshEditSession();
    SkeletonEditSession* skeleton = ActiveSkeletonEditSession();
    const int activeMode = skeleton && skeleton->enabled ? 2 :
        mesh && mesh->enabled ? 1 : 0;
    const auto open = [&](const char* label, const char* tool)
    {
        if (button(label))
        {
            m_toolbarPopupTool = tool;
            m_toolbarPopupScene = scene;
            m_toolbarPopupMode = activeMode;
            ImGui::OpenPopup("##ToolbarToolPopup");
        }
    };
    const auto showError = [&](const char* message)
    {
        if (!message || !*message) return;
        if (!row.Next(12.f)) return;
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored({1.f, .55f, .3f, 1.f}, "!");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", message);
    };
    if (skeleton && skeleton->enabled)
    {
        SyncSkeletonEditSelection(scene, *skeleton);
        if (skeleton->submode == 0)
        {
            open("Bone...", "Bone Settings");
            if (iconButton(0xE710, u8"\uE710", " Bone", "AddBone",
                "Add Bone", "Add child bone"))
                ApplySkeletonBoneAction(scene, *skeleton, 0);
            if (iconButton(0xE738, u8"\uE738", " Bone", "RemoveBone",
                "Remove Bone", "Remove selected bone"))
                ApplySkeletonBoneAction(scene, *skeleton, 1);
            if (button("Bind Pose")) ApplySkeletonBoneAction(scene, *skeleton, 2);
            open("Bone Transform...", "Bone Transform");
        }
        else
        {
            open("Brush...", "Brush Settings");
            if (m_toolbarVisibility.save && mesh &&
                iconButton(0xE74E, u8"\uE74E", mesh->dirty ? " *" : "",
                    "SaveWeights", mesh->dirty ? "Save Weights *" : "Save Weights",
                    "Save Weights"))
            {
                FinishSkeletonPaintStroke(*skeleton);
                SaveMeshEditSession(*mesh);
            }
        }
        showError(skeleton->error.c_str());
    }
    else if (mesh && mesh->enabled)
    {
        SyncMeshEditSelection(scene, *mesh);
        const bool meshReady = mesh->activeMesh != nullptr;
        const bool topologyReady = meshReady &&
            !mesh->activeMesh->HasMorphTargets();
        if (button("Mesh Tools..."))
        {
            m_meshToolbarSearch[0] = '\0';
            m_meshToolbarScene = scene;
            m_meshToolbarSelectionMode = mesh->selectionMode;
            ImGui::OpenPopup("##MeshToolChooser");
        }
        const char* directTool = nullptr;
        const char* settingsTool = nullptr;
        if (ImGui::IsPopupOpen("##MeshToolChooser"))
        {
            ImGui::SetNextWindowSizeConstraints({240.f, 0.f}, {360.f, 500.f});
            constexpr ImGuiWindowFlags chooserFlags = ImGuiWindowFlags_NoDocking |
                ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                ImGuiWindowFlags_AlwaysAutoResize;
            if (ImGui::BeginPopup("##MeshToolChooser", chooserFlags))
            {
                if (m_meshToolbarScene != scene ||
                    m_meshToolbarSelectionMode != mesh->selectionMode)
                    ImGui::CloseCurrentPopup();
                else
                {
                    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
                    ImGui::InputTextWithHint("##MeshToolSearch", "Search mesh tools",
                        m_meshToolbarSearch, sizeof(m_meshToolbarSearch));
                    ImGui::Separator();
                    struct MeshToolChoice
                    {
                        const char* label;
                        const char* tool;
                        int selectionMode;
                        bool settings;
                    };
                    constexpr MeshToolChoice choices[] = {
                        {"Transform", "Transform", -1, true},
                        {"Weld vertices", "Weld vertices", 0, false},
                        {"Split edge", "Split edge", 1, false},
                        {"Bevel edge", "Bevel edge", 1, true},
                        {"Loop cut", "Loop cut", 1, false},
                        {"Fill boundary", "Fill boundary", 1, false},
                        {"Bridge boundaries", "Bridge boundaries", 1, false},
                        {"Extrude face", "Extrude face", 2, true},
                        {"Inset face", "Inset face", 2, true},
                        {"Duplicate faces", "Duplicate faces", 2, true},
                        {"Delete selection", "Delete selection", -1, false},
                        {"Soft selection", "Soft selection", -1, true},
                        {"Subdivide", "Subdivide", 2, false},
                        {"Bisect", "Bisect", -1, true},
                        {"Knife", "Knife", -1, true},
                        {"Dissolve vertices", "Dissolve vertices", 0, false},
                        {"Dissolve edges", "Dissolve edges", 1, false},
                        {"Mirror", "Mirror", 2, true},
                        {"Smooth / relax", "Smooth", -1, true},
                    };
                    std::string search = m_meshToolbarSearch;
                    std::transform(search.begin(), search.end(), search.begin(),
                        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    bool hasMatch = false;
                    for (const MeshToolChoice& choice : choices)
                    {
                        std::string label = choice.label;
                        std::transform(label.begin(), label.end(), label.begin(),
                            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                        if (label.find(search) == std::string::npos) continue;
                        hasMatch = true;
                        const bool available = (choice.selectionMode < 0 ||
                            choice.selectionMode == mesh->selectionMode) &&
                            (std::string_view(choice.tool) == "Transform" || std::string_view(choice.tool) == "Soft selection"
                                ? meshReady : topologyReady);
                        ImGui::BeginDisabled(!available);
                        if (ImGui::Selectable(choice.label))
                        {
                            if (choice.settings) settingsTool = choice.tool;
                            else directTool = choice.tool;
                            ImGui::CloseCurrentPopup();
                        }
                        ImGui::EndDisabled();
                    }
                    if (!hasMatch) ImGui::TextDisabled("No matching tools");
                }
                ImGui::EndPopup();
            }
        }
        if (directTool)
        {
            m_toolbarDirectTool = directTool;
            DrawMeshEditTools(ui);
            m_toolbarDirectTool.clear();
        }
        if (settingsTool)
        {
            m_toolbarPopupTool = settingsTool;
            m_toolbarPopupScene = scene;
            m_toolbarPopupMode = activeMode;
            ImGui::OpenPopup("##ToolbarToolPopup");
        }
        ImGui::BeginDisabled(!meshReady);
        if (m_toolbarVisibility.save &&
            iconButton(0xE74E, u8"\uE74E", mesh->dirty ? " *" : "",
                "SaveMesh", mesh->dirty ? "Save Mesh *" : "Save Mesh",
                "Save Mesh"))
            SaveMeshEditSession(*mesh);
        ImGui::EndDisabled();
        if (m_activeSceneAssetDocument &&
            m_activeSceneAssetDocument->meshStage)
            open("Vertex Attributes...", "Vertex Attributes");
        if (m_activeSceneAssetDocument &&
            m_activeSceneAssetDocument->meshStage)
            open("UV Map...", "UV Map");
        open("UV unwrap...", "UV unwrap");
        showError(mesh->toolError.c_str());
    }
    else if (m_activeSceneAssetDocument &&
        m_activeSceneAssetDocument->meshStage)
    {
        open("Vertex Attributes...", "Vertex Attributes");
        if (m_toolbarVisibility.save &&
            iconButton(0xE74E, u8"\uE74E", "", "SaveStageMesh",
                "Save Mesh", "Save Mesh"))
            SaveSceneAssetDocument(*m_activeSceneAssetDocument);
    }
    else
    {
        if (m_activeSceneAssetDocument &&
            m_activeSceneAssetDocument->objectStage)
            open("Hierarchy...", "Hierarchy");
    }

    if (ImGui::IsPopupOpen("##ToolbarToolPopup"))
    {
        ImGui::SetNextWindowSizeConstraints({290.f, 0.f}, {460.f, 650.f});
        constexpr ImGuiWindowFlags popupFlags = ImGuiWindowFlags_NoDocking |
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_AlwaysAutoResize;
        if (ImGui::BeginPopup("##ToolbarToolPopup", popupFlags))
        {
            if (m_toolbarPopupScene != scene ||
                m_toolbarPopupMode != activeMode)
            {
                ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
                m_toolbarPopupTool.clear();
                return;
            }
            ImGui::TextUnformatted(m_toolbarPopupTool.c_str());
            ImGui::Separator();
            if (m_toolbarPopupTool == "Bone Transform")
                DrawObjectEditTools(ui);
            else if (m_toolbarPopupTool == "Hierarchy" &&
                m_activeSceneAssetDocument)
                DrawObjectStageTools(ui, *m_activeSceneAssetDocument);
            else if ((m_toolbarPopupTool == "Vertex Attributes" ||
                m_toolbarPopupTool == "UV Map") &&
                m_activeSceneAssetDocument)
                DrawMeshStageTools(ui, *m_activeSceneAssetDocument);
            else if (m_toolbarPopupTool == "Bone Settings" ||
                m_toolbarPopupTool == "Brush Settings")
                DrawSkeletonEditTools(ui);
            else
                DrawMeshEditTools(ui);
            ImGui::EndPopup();
        }
    }
}

void EditorState::DrawGlobalToolbar(IEditorUi& ui, ToolbarSection section,
    bool singleRow, bool* overflow)
{
    if (overflow) *overflow = false;
    if (m_activeAnimationDocument)
    {
        if (section == ToolbarSection::View)
        {
            auto* preview = m_activeAnimationDocument->poseScene.get();
            ToolbarRow row{singleRow, overflow};
            if (preview && row.Next(28.f) &&
                ViewIconButton("##AnimationViewBones", ViewIcon::Bones,
                    Engine::Editor::EditorViewState::For(*preview).bonesVisible, "Show or hide animation bones"))
            {
                Engine::Editor::EditorViewState::For(*preview).bonesVisible = !Engine::Editor::EditorViewState::For(*preview).bonesVisible;
                if (m_renderer) m_renderer->MarkDirty();
            }
        }
        auto& document = *m_activeAnimationDocument;
        if (section == ToolbarSection::Tools && document.view)
        {
            ToolbarRow row{singleRow, overflow};
            document.view->DrawPoseToolbar(
                [&](float width) { return row.Next(width); }, true, !singleRow);
        }
        if (section == ToolbarSection::Mode)
        {
            ToolbarRow row{singleRow, overflow};
            ImGui::PushID(&document);
            ImGui::BeginDisabled(!document.sourceManager);
            if (row.Next(ToolbarButtonWidth("Key pose")) && ui.Button("Key pose"))
            {
                document.playing = false;
                AddAnimationRowKeys(document);
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("Add keys for the selected bone or timeline rows at the playhead.");
            if (row.Next(ImGui::CalcTextSize("Auto Key").x + ImGui::GetFrameHeight() +
                    ImGui::GetStyle().ItemInnerSpacing.x))
                ui.Checkbox("Auto Key", &document.autoKey);
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        return;
    }
    if (m_gameViewFocused)
    {
        m_toolbarPopupTool.clear();
        m_toolbarPopupScene = nullptr;
        return;
    }
    if (m_activeAssetDocument)
    {
        m_toolbarPopupTool.clear();
        m_toolbarPopupScene = nullptr;
        ToolbarRow row{singleRow, overflow};
        if (section == ToolbarSection::Paint && m_toolbarVisibility.paintTools)
        {
            m_activeAssetDocument->DrawPaintToolbar(ui,
                m_projectSettings.assetsDirectory, singleRow, overflow);
            return;
        }
        if (section == ToolbarSection::File && m_toolbarVisibility.save)
        {
            ImGui::BeginDisabled(!m_playModeSceneSnapshot.empty());
            const std::string save = ToolbarIconLabel(0xE74E, u8"\uE74E",
                "", "SaveAsset", "Save Asset");
            if (row.Next(ToolbarButtonWidth(save.c_str())) &&
                ToolbarIconButton(0xE74E, u8"\uE74E", "",
                "SaveAsset", "Save Asset", "Save Asset")) SaveScene();
            const std::string saveAll = ToolbarIconLabel(0xE74E, u8"\uE74E",
                " All", "SaveAllAssets", "Save All");
            if (row.Next(ToolbarButtonWidth(saveAll.c_str())) &&
                ToolbarIconButton(0xE74E, u8"\uE74E", " All",
                "SaveAllAssets", "Save All", "Save All")) SaveAll();
            ImGui::EndDisabled();
        }
        if (section == ToolbarSection::Edit && m_toolbarVisibility.undoRedo)
        {
            ImGui::BeginDisabled(!CanUndo() ||
                !m_playModeSceneSnapshot.empty());
            const std::string undo = ToolbarIconLabel(0xE7A7, u8"\uE7A7",
                "", "UndoAsset", "Undo");
            if (row.Next(ToolbarButtonWidth(undo.c_str())) &&
                ToolbarIconButton(0xE7A7, u8"\uE7A7", "",
                "UndoAsset", "Undo", "Undo")) Undo();
            ImGui::EndDisabled();
            ImGui::BeginDisabled(!CanRedo() ||
                !m_playModeSceneSnapshot.empty());
            const std::string redo = ToolbarIconLabel(0xE7A6, u8"\uE7A6",
                "", "RedoAsset", "Redo");
            if (row.Next(ToolbarButtonWidth(redo.c_str())) &&
                ToolbarIconButton(0xE7A6, u8"\uE7A6", "",
                "RedoAsset", "Redo", "Redo")) Redo();
            ImGui::EndDisabled();
        }
        return;
    }
    Engine::Scene::Scene* scene = GetActiveDocumentScene();
    if (!scene) return;
    SceneView* view = GetGlobalToolbarSceneView();
    if (!view) return;

    if (section == ToolbarSection::Tools)
    {
        DrawToolbarTools(ui, singleRow, overflow);
        return;
    }

    MeshEditSession& mesh = m_activeSceneAssetDocument
        ? m_activeSceneAssetDocument->meshEdit
        : m_prefabDocumentFocused ? m_editSessions->prefabMesh : m_editSessions->mainMesh;
    SkeletonEditSession& skeleton = m_activeSceneAssetDocument
        ? m_activeSceneAssetDocument->skeletonEdit
        : m_prefabDocumentFocused ? m_editSessions->prefabSkeleton : m_editSessions->mainSkeleton;
    ToolbarRow row{singleRow, overflow};
    if (section == ToolbarSection::Paint && mesh.enabled &&
        m_toolbarVisibility.paintTools &&
        !(skeleton.enabled && skeleton.submode == 1))
    {
        if (row.Next(ToolbarButtonWidth(mesh.vertexPaintMode ?
                "Leave Paint" : "Paint Mesh")) &&
            ImGui::Button(mesh.vertexPaintMode ? "Leave Paint" : "Paint Mesh",
                {0.f, 20.f}))
        {
            FinishVertexPaintStroke(mesh);
            FinishTexturePaintStroke(mesh);
            mesh.vertexPaintMode = !mesh.vertexPaintMode;
            mesh.vertexPaintTool = mesh.vertexPaintMode ? 1 : 0;
            view->AllowObjectTransform = !mesh.vertexPaintMode;
        }
        if (!mesh.vertexPaintMode) return;
        const char* tools[]{ "Cursor", "Brush", "Eraser", "Bucket" };
        if (row.Next(85.f))
        {
            ui.SetNextItemWidth(85.f);
            int selectedTool = mesh.vertexPaintTool;
            if (ui.Combo("##VertexPaintTool", &selectedTool, tools, 4))
            {
                FinishVertexPaintStroke(mesh);
                FinishTexturePaintStroke(mesh);
                mesh.vertexPaintTool = selectedTool;
                view->AllowObjectTransform = selectedTool == 0;
            }
        }
        if (row.Next(ToolbarButtonWidth("Paint...")) &&
            ImGui::Button("Paint...", {0.f, 20.f}))
            ImGui::OpenPopup("##VertexPaintOptions");
        if (mesh.vertexPaintTool == 1 || mesh.vertexPaintTool == 2)
            if (row.Next(70.f))
            {
                ui.SetNextItemWidth(70.f);
                ui.SliderFloat("##VertexPaintSize", &mesh.vertexBrush.size,
                    2.f, 250.f);
            }
        if (ImGui::BeginPopup("##VertexPaintOptions"))
        {
            ImGui::TextUnformatted("Mesh Paint Options");
            ImGui::Separator();
            const char* targets[]{ "Vertex colors", "Material texture" };
            if (ui.Combo("Paint target", &mesh.paintTarget, targets, 2))
            {
                FinishVertexPaintStroke(mesh);
                FinishTexturePaintStroke(mesh);
            }
            if (mesh.paintTarget == 1)
            {
                ImGui::Checkbox("Mirror local X", &mesh.paintMirrorX);
                ImGui::Checkbox("Alpha Lock", &mesh.textureAlphaLock);
                const char* slots[]{ "Base color", "Metallic / roughness",
                    "Normal", "Occlusion", "Emissive", "Height" };
                if (ui.Combo("Material slot", &mesh.textureSlot, slots, 6))
                    FinishTexturePaintStroke(mesh);
                auto* material = mesh.activeMesh && mesh.activeMesh->Owner
                    ? mesh.activeMesh->Owner->GetComponent<Engine::Components::Material>()
                    : nullptr;
                int uvSet = 0;
                std::shared_ptr<Engine::Components::Texture> texture;
                if (material)
                    switch (mesh.textureSlot)
                    {
                    case 0: texture = material->baseColorTexture;
                        uvSet = material->baseColorUvSet; break;
                    case 1: texture = material->metallicRoughnessTexture;
                        uvSet = material->metallicRoughnessUvSet; break;
                    case 2: texture = material->normalTexture;
                        uvSet = material->normalUvSet; break;
                    case 3: texture = material->occlusionTexture;
                        uvSet = material->occlusionUvSet; break;
                    case 4: texture = material->emissiveTexture;
                        uvSet = material->emissiveUvSet; break;
                    case 5: texture = material->heightTexture;
                        uvSet = material->heightUvSet; break;
                    }
                if (texture)
                {
                    ui.ValueLabel("Texture", texture->GetFilePath().c_str());
                    const std::string set = std::to_string(uvSet);
                    ui.ValueLabel("UV set", set.c_str());
                }
                else ui.ColoredLabel("Assign a PNG to this material slot first.",
                    {1.f, .6f, .3f, 1.f});
            }
            else
            {
                ImGui::Checkbox("Mirror local X", &mesh.paintMirrorX);
                if (mesh.selectionMode == 0)
                    ImGui::Checkbox("Selected vertices only",
                        &mesh.vertexSelectionMask);
                else if (mesh.vertexSelectionMask)
                    ui.ColoredLabel("Select vertices to use the selection mask.",
                        {1.f, .6f, .3f, 1.f});
            }
            Paint::DrawBrushPreview(mesh.vertexBrush);
            namespace fs = std::filesystem;
            const fs::path root = m_projectSettings.assetsDirectory.empty() ?
                fs::path("Assets") : fs::path(m_projectSettings.assetsDirectory);
            std::vector<fs::path> paths;
            std::error_code error;
            if (fs::is_directory(root, error))
                for (fs::recursive_directory_iterator it(root,
                        fs::directory_options::skip_permission_denied,
                        error), end; !error && it != end; it.increment(error))
                    if (it->is_regular_file() &&
                        it->path().extension() == ".brush")
                        paths.push_back(it->path());
            std::sort(paths.begin(), paths.end());
            std::vector<std::string> labels{ "Custom" };
            int choice = 0;
            for (const auto& path : paths)
            {
                labels.push_back(path.lexically_relative(root).string());
                if (path.string() == mesh.vertexBrushPresetPath)
                    choice = static_cast<int>(labels.size()) - 1;
            }
            std::vector<const char*> names;
            for (const auto& label : labels) names.push_back(label.c_str());
            if (ui.Combo("Brush preset", &choice, names.data(),
                static_cast<int>(names.size())))
            {
                if (choice == 0) mesh.vertexBrushPresetPath.clear();
                else
                {
                    Paint::BrushPreset loaded;
                    if (Paint::LoadBrushPreset(paths[choice - 1], loaded,
                        mesh.toolError))
                    {
                        mesh.vertexBrush = std::move(loaded);
                        mesh.vertexBrushPresetPath = paths[choice - 1].string();
                    }
                }
            }
            char presetName[128]{};
            const size_t nameLength = std::min(mesh.vertexBrush.name.size(),
                sizeof(presetName) - 1);
            std::copy_n(mesh.vertexBrush.name.data(), nameLength, presetName);
            if (ui.InputText("Preset name", presetName, sizeof(presetName)))
                mesh.vertexBrush.name = presetName;
            const auto savePreset = [&](bool duplicate)
            {
                const fs::path directory = root / "Brushes";
                std::error_code createError;
                fs::create_directories(directory, createError);
                if (createError)
                { mesh.toolError = createError.message(); return; }
                fs::path path = mesh.vertexBrushPresetPath;
                if (duplicate || path.empty())
                {
                    std::string base = mesh.vertexBrush.name.empty() ?
                        "Brush" : mesh.vertexBrush.name;
                    for (char& ch : base)
                        if (ch == '/' || ch == '\\' || ch == ':' || ch == '*' ||
                            ch == '?' || ch == '"' || ch == '<' || ch == '>' ||
                            ch == '|') ch = '_';
                    path = directory / (base + ".brush");
                    for (int suffix = 2; fs::exists(path); ++suffix)
                        path = directory /
                            (base + " " + std::to_string(suffix) + ".brush");
                }
                if (Paint::SaveBrushPreset(path, mesh.vertexBrush,
                    mesh.toolError)) mesh.vertexBrushPresetPath = path.string();
            };
            if (ui.Button("Create brush asset")) savePreset(true);
            if (!mesh.vertexBrushPresetPath.empty() &&
                ui.Button("Save brush asset")) savePreset(false);
            if (!mesh.vertexBrushPresetPath.empty() &&
                ui.Button("Duplicate brush asset")) savePreset(true);
            ui.ColorEdit4("Paint color", mesh.vertexPaintColor);
            if (mesh.vertexPaintTool == 3)
                ui.SliderFloat("Color tolerance",
                    &mesh.vertexBucketTolerance, 0.f, 1.f);
            ui.SliderFloat("Size", &mesh.vertexBrush.size, 2.f, 250.f);
            ui.SliderFloat("Hardness", &mesh.vertexBrush.hardness, 0.f, 1.f);
            ui.SliderFloat("Strength", &mesh.vertexBrush.strength, 0.f, 1.f);
            ui.SliderFloat("Opacity", &mesh.vertexBrush.opacity, 0.f, 1.f);
            ui.SliderFloat("Flow", &mesh.vertexBrush.flow, 0.f, 1.f);
            ui.SliderFloat("Spacing", &mesh.vertexBrush.spacing, 0.f, 1.f);
            ui.SliderFloat("Pressure size", &mesh.vertexBrush.pressureSize,
                0.f, 1.f);
            ui.SliderFloat("Pressure strength",
                &mesh.vertexBrush.pressureStrength, 0.f, 1.f);
            if (mesh.vertexBrush.shape != 0 ||
                mesh.vertexBrush.rotation != 0.f ||
                mesh.vertexBrush.scatter != 0.f ||
                mesh.vertexBrush.falloff < 0 ||
                mesh.vertexBrush.falloff > 2)
                ui.ColoredLabel("This preset has unsupported mesh paint settings; brush strokes are blocked.",
                    {1.f, .6f, .3f, 1.f});
            if (!mesh.toolError.empty())
                ui.ColoredLabel(mesh.toolError.c_str(), {1.f, .4f, .3f, 1.f});
            ImGui::EndPopup();
        }
        return;
    }
    if (section == ToolbarSection::Paint && skeleton.enabled &&
        skeleton.submode == 1 && m_toolbarVisibility.paintTools)
    {
        const char* tools[]{ "Cursor", "Brush", "Eraser", "Bucket" };
        if (row.Next(82.f))
        {
            ui.SetNextItemWidth(82.f);
            int activeTool = skeleton.paintTool;
            if (ui.Combo("##GlobalPaintTool", &activeTool, tools, 4))
            {
                FinishSkeletonPaintStroke(skeleton);
                skeleton.paintTool = activeTool;
                view->AllowObjectTransform = activeTool == 0;
            }
            ui.Tooltip("Switch between object selection and weight painting");
        }
        if (row.Next(ToolbarButtonWidth("Paint...")) &&
            ImGui::Button("Paint...", {0.f, 20.f}))
        {
            m_toolbarPopupTool = "Brush Settings";
            m_toolbarPopupScene = scene;
            m_toolbarPopupMode = 2;
            ImGui::OpenPopup("##ToolbarToolPopup");
        }
        if (skeleton.paintTool == 1)
        {
            const char* brushes[]{ "Add", "Subtract", "Replace", "Smooth",
                "Normalize" };
            if (row.Next(94.f))
            {
                ui.SetNextItemWidth(94.f);
                ui.Combo("##GlobalWeightBrush", &skeleton.brushOperation,
                    brushes, 5);
                ui.Tooltip("Weight paint operation");
            }
            if (row.Next(65.f))
            {
                ui.SetNextItemWidth(65.f);
                ui.SliderFloat("##GlobalBrushSize", &skeleton.brushRadius,
                    2.f, 250.f);
                ui.Tooltip("Brush size in pixels");
            }
        }
        else if (skeleton.paintTool == 2 && row.Next(65.f))
        {
            ui.SetNextItemWidth(65.f);
            ui.SliderFloat("##GlobalEraserSize", &skeleton.brushRadius,
                2.f, 250.f);
            ui.Tooltip("Eraser size in pixels");
        }
        else if (skeleton.paintTool == 3 && row.Next(74.f))
        {
            ui.SetNextItemWidth(74.f);
            ui.SliderFloat("##GlobalBucketTolerance",
                &skeleton.bucketTolerance, 0.f, 1.f);
            ui.Tooltip("Bucket tolerance for connected surface weights");
        }
        if (m_toolbarVisibility.save && mesh.dirty &&
            row.Next(ToolbarButtonWidth("Save *")) &&
            ImGui::Button("Save *", {0.f, 20.f}))
        {
            FinishSkeletonPaintStroke(skeleton);
            SaveMeshEditSession(mesh);
        }
        if (ImGui::IsPopupOpen("##ToolbarToolPopup"))
        {
            ImGui::SetNextWindowSizeConstraints({290.f, 0.f},
                {460.f, 650.f});
            constexpr ImGuiWindowFlags popupFlags = ImGuiWindowFlags_NoDocking |
                ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                ImGuiWindowFlags_AlwaysAutoResize;
            if (ImGui::BeginPopup("##ToolbarToolPopup", popupFlags))
            {
                ImGui::TextUnformatted("Paint Options");
                ImGui::Separator();
                DrawSkeletonEditTools(ui);
                ImGui::EndPopup();
            }
        }
        return;
    }
    const bool showEditMode = section == ToolbarSection::Mode &&
        m_toolbarVisibility.editMode && row.Next(105.f);
    if (showEditMode && m_activeSceneAssetDocument &&
        m_activeSceneAssetDocument->modelStage &&
        m_activeSceneAssetDocument->focusPicker)
    {
        ui.SetNextItemWidth(105.f);
        m_activeSceneAssetDocument->focusPicker(ui);
    }
    else if (showEditMode && m_activeSceneAssetDocument &&
        m_activeSceneAssetDocument->meshStage)
    {
        ImGui::AlignTextToFramePadding();
        ui.Label("Mesh");
    }
    else if (showEditMode)
    {
        int mode = skeleton.enabled ? 2 : mesh.enabled ? 1 :
            view->GetEditMode() == SceneEditMode::Terrain ? 3 : 0;
        ui.SetNextItemWidth(105.f);
        if (ui.Combo("##GlobalEditMode", &mode, EditModeNames, 4))
            ChooseEditMode(*scene, *view, mesh, skeleton, mode);
        ui.Tooltip("Edit mode");
    }
    if (section == ToolbarSection::File && m_toolbarVisibility.save)
    {
        ImGui::BeginDisabled(!m_playModeSceneSnapshot.empty());
        const char* saveLabel = ActiveDocumentSaveLabel();
        const std::string save = ToolbarIconLabel(0xE74E, u8"\uE74E",
            "", "SaveCurrent", saveLabel);
        if (row.Next(ToolbarButtonWidth(save.c_str())) &&
            ToolbarIconButton(0xE74E, u8"\uE74E", "",
            "SaveCurrent", saveLabel, saveLabel))
            SaveActiveDocument();
        const std::string saveAll = ToolbarIconLabel(0xE74E, u8"\uE74E",
            " All", "SaveAll", "Save All");
        if (row.Next(ToolbarButtonWidth(saveAll.c_str())) &&
            ToolbarIconButton(0xE74E, u8"\uE74E", " All",
            "SaveAll", "Save All", "Save All")) SaveAll();
        ImGui::EndDisabled();
    }
    if (section == ToolbarSection::Edit && m_toolbarVisibility.undoRedo)
    {
        ImGui::BeginDisabled(!CanUndo() ||
            !m_playModeSceneSnapshot.empty());
        const std::string undo = ToolbarIconLabel(0xE7A7, u8"\uE7A7",
            "", "UndoDocument", "Undo");
        if (row.Next(ToolbarButtonWidth(undo.c_str())) &&
            ToolbarIconButton(0xE7A7, u8"\uE7A7", "",
            "UndoDocument", "Undo", "Undo")) Undo();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!CanRedo() ||
            !m_playModeSceneSnapshot.empty());
        const std::string redo = ToolbarIconLabel(0xE7A6, u8"\uE7A6",
            "", "RedoDocument", "Redo");
        if (row.Next(ToolbarButtonWidth(redo.c_str())) &&
            ToolbarIconButton(0xE7A6, u8"\uE7A6", "",
            "RedoDocument", "Redo", "Redo")) Redo();
        ImGui::EndDisabled();
    }

    Engine::Core::Object* selectedObject = Engine::Editor::EditorViewState::For(*scene).selectedObject;
    Engine::Core::Object* prefabRoot = selectedObject
        ? selectedObject->GetPrefabInstanceRoot() : nullptr;
    if (section == ToolbarSection::Prefab && m_toolbarVisibility.prefabActions && prefabRoot && prefabRoot->Prefab)
    {
        ImGui::BeginDisabled(!m_playModeSceneSnapshot.empty());
        const bool hasOverrides =
            Engine::Serialization::SceneSerializer::HasPrefabOverrides(
                *prefabRoot, true);
        const std::string edit = ToolbarIconLabel(0xE70F, u8"\uE70F",
            "", "EditPrefab", "Edit Prefab");
        if (row.Next(ToolbarButtonWidth(edit.c_str())) &&
            ToolbarIconButton(0xE70F, u8"\uE70F", "",
            "EditPrefab", "Edit Prefab", "Edit Prefab"))
            RunPrefabAction(*scene, *prefabRoot, PrefabAction::Edit);
        ui.BeginDisabled(!hasOverrides);
        if (row.Next(ToolbarButtonWidth("Apply Overrides")) &&
            ui.Button("Apply Overrides"))
            RunPrefabAction(*scene, *prefabRoot, PrefabAction::ApplyOverrides);
        if (row.Next(ToolbarButtonWidth("Apply All")) &&
            ui.Button("Apply All"))
            RunPrefabAction(*scene, *prefabRoot, PrefabAction::ApplyAll);
        const std::string revert = ToolbarIconLabel(0xE72C, u8"\uE72C",
            "", "RevertPrefab", "Revert");
        if (row.Next(ToolbarButtonWidth(revert.c_str())) &&
            ToolbarIconButton(0xE72C, u8"\uE72C", "",
            "RevertPrefab", "Revert", "Revert prefab overrides"))
            RunPrefabAction(*scene, *prefabRoot, PrefabAction::Revert);
        ui.EndDisabled();
        if (row.Next(ToolbarButtonWidth("Unpack Prefab")) &&
            ui.Button("Unpack Prefab"))
            RunPrefabAction(*scene, *prefabRoot, PrefabAction::Unpack);
        ImGui::EndDisabled();
    }

    if (section == ToolbarSection::Mode && m_toolbarVisibility.modeTools && skeleton.enabled)
    {
        int submode = skeleton.submode;
        if (row.Next(110.f))
        {
            ui.SetNextItemWidth(110.f);
            if (ui.Combo("##GlobalSkeletonTool", &submode, SkeletonSubmodeNames, 2))
                ChooseSkeletonSubmode(*scene, *view, skeleton, submode);
            ui.Tooltip("Skeleton tool");
        }
    }
    else if (section == ToolbarSection::Mode && m_toolbarVisibility.modeTools && mesh.enabled)
    {
        if (row.Next(80.f))
        {
            ui.SetNextItemWidth(80.f);
            if (ui.Combo("##GlobalMeshElement", &mesh.selectionMode,
                MeshElementNames, 3))
                ResetMeshElementSelection(mesh);
            ui.Tooltip("Mesh element");
        }
        if (row.Next(70.f))
        {
            ui.SetNextItemWidth(70.f);
            ui.Combo("##GlobalSelectionTool", &mesh.selectionTool,
                SelectionToolNames, 3);
            ui.Tooltip("Selection tool");
        }
    }
    if (section == ToolbarSection::Transform && m_toolbarVisibility.transformTools)
    {
        const char* toolIds[]{ "##HeaderHand", "##HeaderMove", "##HeaderRotate", "##HeaderScale" };
        for (int index = 0; index < 4; ++index)
        {
            const bool selected = !view->IsDecalToolEnabled() && view->GetTransformTool() == TransformTools[index];
            if (row.Next(28.f) &&
                TransformIconButton(toolIds[index], TransformTools[index], selected, TransformToolNames[index]))
                view->SetTransformTool(TransformTools[index]);
        }
        if (view->GetEditMode() == SceneEditMode::Object && row.Next(28.f) &&
            ViewIconButton("##HeaderDecal", ViewIcon::Decal, view->IsDecalToolEnabled(),
                "Paint decals (G): click a surface to put an image on it"))
            view->SetDecalToolEnabled(!view->IsDecalToolEnabled());
        auto snap = EditorViewportSettings::GetSnap();
        if (row.Next(48.f))
        {
            const bool snapping = snap.enabled;
            if (snapping) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            if (ImGui::Button("Snap##HeaderSnap", { 48.f, 0.f })) snap.enabled = !snap.enabled;
            if (snapping) ImGui::PopStyleColor();
            ImGui::SetItemTooltip("Move, rotate and scale objects in steps (right-click: their sizes)");
            if (ImGui::BeginPopupContextItem("##HeaderSnapSteps"))
            {
                DrawSnapSteps(snap);
                ImGui::EndPopup();
            }
            EditorViewportSettings::SetSnap(snap);
        }
    }
    if (section == ToolbarSection::View && m_toolbarVisibility.sceneDisplay)
    {
        if (row.Next(28.f) && ViewIconButton("##ViewBones", ViewIcon::Bones,
            Engine::Editor::EditorViewState::For(*scene).bonesVisible,
            "Show or hide all bone overlays in the Scene View"))
        {
            EditorViewportSettings::SetBonesVisible(!Engine::Editor::EditorViewState::For(*scene).bonesVisible);
            EditorViewportSettings::Apply(*scene);
        }
        if (row.Next(28.f) && ViewIconButton("##ViewGrid", ViewIcon::Grid,
            scene->settings.showGrid, "Show or hide the scene grid"))
            scene->settings.showGrid = !scene->settings.showGrid;
        Engine::Core::Object* selected = Engine::Editor::EditorViewState::For(*scene).selectedObject;
        const bool hasOverlays = (selected && Engine::Editor::EditorViewState::OverlaysOf(selected) != 0) ||
            EditorViewportSettings::AreCollidersVisible() ||
            EditorViewportSettings::AreMeshNormalsVisible() ||
            EditorViewportSettings::AreBoundsVisible() ||
            EditorViewportSettings::AreLightVolumesVisible() ||
            EditorViewportSettings::AreCameraFrustumsVisible() ||
            EditorViewportSettings::AreImpostorBordersVisible();
        if (row.Next(28.f) && ViewIconButton("##ViewOverlays",
            ViewIcon::Overlays, hasOverlays,
            "Scene View visuals, fly speed and selected object controls"))
            ImGui::OpenPopup("##ViewOverlayOptions");
        if (ImGui::BeginPopup("##ViewOverlayOptions"))
        {
            DrawViewOverlayOptions(*scene, selected);
            ImGui::EndPopup();
        }
        if (row.Next(28.f) && ViewIconButton("##ViewViewpoints", ViewIcon::Viewpoints, false,
            "Viewpoints: jump the Scene View to a scene camera, or set the selected camera from this view"))
            ImGui::OpenPopup("##ViewViewpointOptions");
        if (ImGui::BeginPopup("##ViewViewpointOptions"))
        {
            DrawViewpointMenu(*scene, selected);
            ImGui::EndPopup();
        }
        int renderMode = view->GetSceneRenderMode();
        if (row.Next(108.f))
        {
            ui.SetNextItemWidth(108.f);
            if (ui.Combo("##GlobalRenderMode", &renderMode, SceneView::RenderModeNames.data(),
                static_cast<int>(SceneView::RenderModeNames.size())))
                view->SetSceneRenderMode(renderMode);
            ui.Tooltip("Scene render mode");
        }
        if (const char* help = RenderModeHelp(renderMode)) ui.Tooltip(help);
        if (renderMode == static_cast<int>(Engine::Model::SceneRenderMode::Performance) &&
            row.Next(56.f))
        {
            DrawPerformanceHeatLegend(*scene);
        }
        const auto lodSummaryStart = std::chrono::steady_clock::now();
        ++m_toolbarTimings.lodSummaryCalls;
        const int maximumObjectLods = CountObjectLods(*scene);
        m_toolbarTimings.lodSummaryMilliseconds += std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - lodSummaryStart).count();
        int displayLod = view->GetTerrainObjectDisplayLod();
        displayLod = std::clamp(displayLod, -1, maximumObjectLods - 1);
        view->SetTerrainObjectDisplayLod(displayLod);
        std::string lodLabel = displayLod < 0 ? "Object LOD Auto"
            : "Object LOD " + std::to_string(displayLod + 1);
        if (row.Next(112.f))
        {
            ui.SetNextItemWidth(112.f);
            if (ImGui::BeginCombo("##TerrainObjectDisplayLod", lodLabel.c_str()))
            {
                if (ImGui::Selectable("Auto", displayLod < 0))
                    view->SetTerrainObjectDisplayLod(-1);
                for (int lod = 0; lod < maximumObjectLods; ++lod)
                {
                    const std::string label = "LOD " + std::to_string(lod + 1);
                    if (ImGui::Selectable(label.c_str(),
                        displayLod == lod))
                        view->SetTerrainObjectDisplayLod(lod);
                }
                ImGui::EndCombo();
            }
            ui.Tooltip("Auto adjusts object detail with distance. A fixed LOD previews that detail at every distance; objects with fewer levels use their last available LOD.");
        }
        if (row.Next(28.f) && ViewIconButton("##ViewUi", ViewIcon::Ui,
            scene->settings.sceneViewUiOverlay,
            "Show or hide scene UI in the editor viewport"))
            scene->settings.sceneViewUiOverlay =
                !scene->settings.sceneViewUiOverlay;
    }
}

// ---------------------------------------------------------------------------
// What the toolbar's buttons and the Tools menu's entries do
// ---------------------------------------------------------------------------
const char* EditorState::ActiveDocumentSaveLabel() const
{
    if (m_activeAnimationDocument) return "Save";
    if (m_activeAssetDocument) return "Save Asset";
    if (m_activeSceneAssetDocument && m_activeSceneAssetDocument->meshStage) return "Save Mesh";
    return m_prefabDocumentFocused || (m_activeSceneAssetDocument && m_activeSceneAssetDocument->prefab)
        ? "Save Prefab" : "Save Scene";
}

void EditorState::SaveActiveDocument()
{
    if (m_activeSceneAssetDocument && !m_activeAnimationDocument && !m_activeAssetDocument)
        SaveSceneAssetDocument(*m_activeSceneAssetDocument);
    else SaveScene();
}

void EditorState::ChooseEditMode(Engine::Scene::Scene& scene, SceneView& view, MeshEditSession& mesh,
    SkeletonEditSession& skeleton, int mode)
{
    SetSkeletonEditMode(&scene, skeleton, mesh, false);
    SetMeshEditMode(&scene, mesh, mode == 1);
    if (mode == 2) SetSkeletonEditMode(&scene, skeleton, mesh, true);
    if (mode == 3) view.SetEditMode(SceneEditMode::Terrain);
}

void EditorState::ChooseSkeletonSubmode(Engine::Scene::Scene& scene, SceneView& view,
    SkeletonEditSession& skeleton, int submode)
{
    FinishSkeletonPaintStroke(skeleton);
    Engine::Editor::EditorViewState::For(scene).SetWeightPaint(nullptr, -1);
    skeleton.submode = submode;
    view.AllowObjectTransform = (submode == 0 && skeleton.boneTool == 0) ||
        (submode == 1 && skeleton.paintTool == 0);
    SyncSkeletonEditSelection(&scene, skeleton);
}

void EditorState::ResetMeshElementSelection(MeshEditSession& mesh)
{
    mesh.selectedElement = 0;
    mesh.selectedElements = { 0 };
    mesh.gizmoDragging = false;
    mesh.gizmoStartPositions.clear();
}

void EditorState::RunPrefabAction(Engine::Scene::Scene& scene, Engine::Core::Object& root, PrefabAction action)
{
    using Serializer = Engine::Serialization::SceneSerializer;
    bool edited = false;
    switch (action)
    {
    case PrefabAction::Edit:
        QueueSceneAssetDocumentOpen(root.Prefab->GetPath());
        break;
    case PrefabAction::ApplyOverrides:
    case PrefabAction::ApplyAll:
        edited = Serializer::ApplyPrefabOverridesToAsset(root, action == PrefabAction::ApplyAll,
            scene.GetGraphicsProvider());
        break;
    case PrefabAction::Revert:
        SelectObject(&root);
        edited = Serializer::RevertPrefabOverrides(root, scene.GetGraphicsProvider());
        break;
    case PrefabAction::Unpack:
        root.Prefab.reset();
        root.ClearPrefabSourceSnapshot();
        edited = true;
        break;
    }
    if (edited) MarkSceneEdited();
}

// ---------------------------------------------------------------------------
// DrawToolbarMenus: the toolbar's controls as entries of the Tools menu
// ---------------------------------------------------------------------------
void EditorState::DrawToolbarMenus(IEditorUi& ui)
{
    // They work whether or not the toolbar shows them, and the Game View having
    // been used last does not take them away.
    struct ShowAll
    {
        ToolbarVisibility& visible;
        bool& gameFocused;
        const ToolbarVisibility savedVisible;
        const bool savedGameFocused;
        ShowAll(ToolbarVisibility& visibility, bool& focused)
            : visible(visibility), gameFocused(focused), savedVisible(visibility), savedGameFocused(focused)
        { visible = {}; gameFocused = false; }
        ~ShowAll() { visible = savedVisible; gameFocused = savedGameFocused; }
    } showAll(m_toolbarVisibility, m_gameViewFocused);

    // What depends on the mode draws the toolbar's own controls.
    const auto controls = [&](const char* id, ToolbarSection section)
    {
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.f, 2.f));
        if (ImGui::BeginChild(id, ImVec2(430.f, 0.f), ImGuiChildFlags_AutoResizeY))
            DrawGlobalToolbar(ui, section, false);
        ImGui::EndChild();
        ImGui::PopStyleVar();
    };
    const auto unavailable = [](bool available, const char* why)
    {
        if (!available && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", why);
    };

    const bool playing = !m_playModeSceneSnapshot.empty();
    if (ImGui::BeginMenu("Document"))
    {
        if (ImGui::MenuItem(ActiveDocumentSaveLabel(), nullptr, false, !playing)) SaveActiveDocument();
        if (ImGui::MenuItem("Save All", nullptr, false, !playing)) SaveAll();
        if (ImGui::MenuItem("Undo", nullptr, false, !playing && CanUndo())) Undo();
        if (ImGui::MenuItem("Redo", nullptr, false, !playing && CanRedo())) Redo();
        ImGui::EndMenu();
    }
    if (m_activeAnimationDocument)
    {
        if (ImGui::BeginMenu("Animation"))
        {
            controls("##Keys", ToolbarSection::Mode);
            ImGui::Separator();
            controls("##Pose", ToolbarSection::Tools);
            if (auto* preview = m_activeAnimationDocument->poseScene.get())
            {
                ImGui::Separator();
                auto& viewState = Engine::Editor::EditorViewState::For(*preview);
                if (ImGui::MenuItem("Show bones", nullptr, viewState.bonesVisible))
                {
                    viewState.bonesVisible = !viewState.bonesVisible;
                    if (m_renderer) m_renderer->MarkDirty();
                }
            }
            ImGui::EndMenu();
        }
        return;
    }

    Engine::Scene::Scene* scene = m_activeAssetDocument ? nullptr : GetActiveDocumentScene();
    SceneView* view = scene ? GetGlobalToolbarSceneView() : nullptr;
    const bool hasView = view != nullptr;
    const char* const needsView = "Open a Scene View to use these.";
    MeshEditSession& mesh = m_activeSceneAssetDocument ? m_activeSceneAssetDocument->meshEdit
        : m_prefabDocumentFocused ? m_editSessions->prefabMesh : m_editSessions->mainMesh;
    SkeletonEditSession& skeleton = m_activeSceneAssetDocument ? m_activeSceneAssetDocument->skeletonEdit
        : m_prefabDocumentFocused ? m_editSessions->prefabSkeleton : m_editSessions->mainSkeleton;

    if (ImGui::BeginMenu("Edit Mode", hasView))
    {
        if (m_activeSceneAssetDocument && m_activeSceneAssetDocument->modelStage &&
            m_activeSceneAssetDocument->focusPicker)
        {
            ui.SetNextItemWidth(160.f);
            m_activeSceneAssetDocument->focusPicker(ui);
        }
        else if (m_activeSceneAssetDocument && m_activeSceneAssetDocument->meshStage)
            ImGui::TextDisabled("A mesh asset is always edited as a mesh.");
        else
        {
            const int current = skeleton.enabled ? 2 : mesh.enabled ? 1 :
                view->GetEditMode() == SceneEditMode::Terrain ? 3 : 0;
            for (int mode = 0; mode < 4; ++mode)
                if (ImGui::MenuItem(EditModeNames[mode], nullptr, current == mode))
                    ChooseEditMode(*scene, *view, mesh, skeleton, mode);
        }
        if (skeleton.enabled)
        {
            ImGui::SeparatorText("Skeleton tool");
            for (int submode = 0; submode < 2; ++submode)
                if (ImGui::MenuItem(SkeletonSubmodeNames[submode], nullptr, skeleton.submode == submode))
                    ChooseSkeletonSubmode(*scene, *view, skeleton, submode);
        }
        else if (mesh.enabled)
        {
            ImGui::SeparatorText("Mesh element");
            for (int element = 0; element < 3; ++element)
                if (ImGui::MenuItem(MeshElementNames[element], nullptr, mesh.selectionMode == element))
                {
                    mesh.selectionMode = element;
                    ResetMeshElementSelection(mesh);
                }
            ImGui::SeparatorText("Selection tool");
            for (int tool = 0; tool < 3; ++tool)
                if (ImGui::MenuItem(SelectionToolNames[tool], nullptr, mesh.selectionTool == tool))
                    mesh.selectionTool = tool;
        }
        ImGui::EndMenu();
    }
    unavailable(hasView, needsView);

    if (ImGui::BeginMenu("Transform", hasView))
    {
        for (int index = 0; index < 4; ++index)
            if (ImGui::MenuItem(TransformToolNames[index], nullptr,
                !view->IsDecalToolEnabled() && view->GetTransformTool() == TransformTools[index]))
                view->SetTransformTool(TransformTools[index]);
        const bool objectMode = view->GetEditMode() == SceneEditMode::Object;
        if (ImGui::MenuItem("Paint decals", "G", view->IsDecalToolEnabled(), objectMode))
            view->SetDecalToolEnabled(!view->IsDecalToolEnabled());
        if (objectMode) ImGui::SetItemTooltip("Click a surface to put an image on it");
        unavailable(objectMode, "Needs the Object edit mode.");
        ImGui::Separator();
        auto snap = EditorViewportSettings::GetSnap();
        ImGui::MenuItem("Snap", nullptr, &snap.enabled);
        ImGui::SetItemTooltip("Move, rotate and scale objects in steps");
        DrawSnapSteps(snap);
        EditorViewportSettings::SetSnap(snap);
        ImGui::EndMenu();
    }
    unavailable(hasView, needsView);

    const bool hasTools = HasToolbarSection(ToolbarSection::Tools);
    if (ImGui::BeginMenu("Edit Tools", hasTools))
    {
        controls("##Tools", ToolbarSection::Tools);
        ImGui::EndMenu();
    }
    unavailable(hasTools, "The tools of the Mesh, Skeleton and Terrain edit modes: choose one under Edit Mode.");

    const bool hasPaint = HasToolbarSection(ToolbarSection::Paint);
    if (ImGui::BeginMenu("Paint", hasPaint))
    {
        controls("##Paint", ToolbarSection::Paint);
        ImGui::EndMenu();
    }
    unavailable(hasPaint, "Needs the Mesh edit mode, the Skeleton mode's Weight Paint, or an open image.");

    if (ImGui::BeginMenu("Scene Display", hasView))
    {
        Engine::Core::Object* selected = Engine::Editor::EditorViewState::For(*scene).selectedObject;
        const bool bones = Engine::Editor::EditorViewState::For(*scene).bonesVisible;
        if (ImGui::MenuItem("Bones", nullptr, bones))
        {
            EditorViewportSettings::SetBonesVisible(!bones);
            EditorViewportSettings::Apply(*scene);
        }
        ImGui::MenuItem("Grid", nullptr, &scene->settings.showGrid);
        ImGui::MenuItem("Scene UI", nullptr, &scene->settings.sceneViewUiOverlay);
        if (scene->IsMode2D())
            if (const auto* camera = scene->editorCamera.GetComponent<Engine::Components::Camera>())
            {
                if (ImGui::MenuItem("Pixel Perfect", nullptr, camera->pixelPerfect))
                    SceneCameraController::SetPixelPerfect(*scene, !camera->pixelPerfect);
                ImGui::SetItemTooltip("Whole screen pixels for each image pixel, at the game camera's "
                    "Pixels Per Unit (%.0f), as the game draws it. Gizmos and picking follow.", camera->pixelsPerUnit);
            }
        ImGui::Separator();
        if (ImGui::BeginMenu("Visuals"))
        {
            DrawViewOverlayOptions(*scene, selected);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Viewpoints"))
        {
            DrawViewpointMenu(*scene, selected);
            ImGui::EndMenu();
        }
        const int renderMode = view->GetSceneRenderMode();
        if (ImGui::BeginMenu("Render mode"))
        {
            for (int mode = 0; mode < static_cast<int>(SceneView::RenderModeNames.size()); ++mode)
            {
                if (ImGui::MenuItem(SceneView::RenderModeNames[mode], nullptr, renderMode == mode))
                    view->SetSceneRenderMode(mode);
                if (const char* help = RenderModeHelp(mode)) ImGui::SetItemTooltip("%s", help);
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Object LOD"))
        {
            const int displayed = view->GetTerrainObjectDisplayLod();
            if (ImGui::MenuItem("Auto", nullptr, displayed < 0)) view->SetTerrainObjectDisplayLod(-1);
            const int lods = CountObjectLods(*scene);
            for (int lod = 0; lod < lods; ++lod)
                if (ImGui::MenuItem(("LOD " + std::to_string(lod + 1)).c_str(), nullptr, displayed == lod))
                    view->SetTerrainObjectDisplayLod(lod);
            ImGui::EndMenu();
        }
        if (renderMode == static_cast<int>(Engine::Model::SceneRenderMode::Performance))
        {
            ImGui::Separator();
            ImGui::TextDisabled("Performance colours (point at them for the costliest draws)");
            DrawPerformanceHeatLegend(*scene);
        }
        ImGui::EndMenu();
    }
    unavailable(hasView, needsView);

    Engine::Core::Object* selected = hasView ? Engine::Editor::EditorViewState::For(*scene).selectedObject : nullptr;
    Engine::Core::Object* root = selected ? selected->GetPrefabInstanceRoot() : nullptr;
    const bool hasPrefab = root && root->Prefab;
    if (ImGui::BeginMenu("Prefab", hasPrefab))
    {
        const bool overrides = !playing && Engine::Serialization::SceneSerializer::HasPrefabOverrides(*root, true);
        const auto action = [&](const char* label, PrefabAction what, bool enabled)
        {
            if (ImGui::MenuItem(label, nullptr, false, enabled)) RunPrefabAction(*scene, *root, what);
        };
        action("Edit Prefab", PrefabAction::Edit, !playing);
        action("Apply Overrides", PrefabAction::ApplyOverrides, overrides);
        action("Apply All", PrefabAction::ApplyAll, overrides);
        action("Revert", PrefabAction::Revert, overrides);
        action("Unpack Prefab", PrefabAction::Unpack, !playing);
        ImGui::EndMenu();
    }
    unavailable(hasPrefab, "Select an object of a prefab instance.");
}

}
