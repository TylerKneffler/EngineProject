#include "Scripts/Utilities/LodReviewPanel.h"
#include "Scripts/Utilities/LodCycle.h"
#include "Scripts/Controllers/FirstPersonController.h"
#include "Core/Components/UI/UIButton.h"
#include "Core/Components/UI/UIImage.h"
#include "Core/Components/UI/UIObject.h"
#include "Core/Components/UI/UIText.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Rendering/Lod/ScreenCoverage.h"
#include "Core/Input/NativeInputSnapshot.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

LodReviewPanel::LodReviewPanel()
{
    SetTypeName(COMPONENT_TYPE_NAME(LodReviewPanel));
    RegisterField("cameraObjectName", cameraObjectName);
    RegisterField("cycleObjectName", cycleObjectName);
    RegisterField("panelObjectName", panelObjectName);
    RegisterField("startVisible", startVisible);
}

namespace
{
struct LodReviewPanelRegistration
{
    LodReviewPanelRegistration() { Engine::Serialization::RegisterComponentType<LodReviewPanel>("LodReviewPanel"); }
};
LodReviewPanelRegistration g_lodReviewPanelRegistration;

using Mode = Engine::Model::SceneRenderMode;
struct RenderButton { const char* action; Mode mode; const char* label; };
const RenderButton RenderButtons[] = {
    {"Lit", Mode::Lit, "Lit"},
    {"Levels", Mode::Levels, "LOD levels"},
    {"Buildings", Mode::Buildings, "Buildings"},
    {"Triangles", Mode::Triangles, "Triangles"},
    {"Wireframe", Mode::Wireframe, "Wireframe"},
    {"Detail", Mode::Detail, "Detail heat"},
    {"Coverage", Mode::Coverage, "Coverage"},
    {"Unlit", Mode::Unlit, "Unlit"},
};

const char* ModeName(Mode mode)
{
    for (const auto& button : RenderButtons)
        if (button.mode == mode) return button.label;
    return "other";
}

Mode CurrentMode()
{
    const int mode = Engine::Rendering::GameViewRenderMode().load();
    return mode < 0 ? Mode::Lit : Mode(mode);
}

// Slider positions within this of a node snap to it (in levels).
constexpr float NodeSnap = .06f;
}

Engine::Core::Object* LodReviewPanel::Find(const std::string& name) const
{
    return Owner ? Owner->FindObjectInSceneByName(name) : nullptr;
}

LodCycle* LodReviewPanel::Cycle() const
{
    auto* object = Find(cycleObjectName);
    return object ? object->GetComponent<LodCycle>() : nullptr;
}

bool LodReviewPanel::Clicked(const char* action)
{
    auto* object = Find(std::string("Review: ") + action);
    auto* button = object ? object->GetComponent<Engine::Components::UIButton>() : nullptr;
    return button && button->ConsumeClick();
}

void LodReviewPanel::SetText(const char* objectName, const std::string& text)
{
    auto* object = Find(objectName);
    if (auto* label = object ? object->GetComponent<Engine::Components::UIText>() : nullptr)
        if (label->text != text) label->text = text;
}

void LodReviewPanel::ShowPanel(bool visible)
{
    m_visible = visible;
    if (auto* panel = Find(panelObjectName)) panel->enabled = visible;
    auto* camera = Find(cameraObjectName);
    if (auto* controller = camera ? camera->GetComponent<FirstPersonController>() : nullptr)
        controller->pointerReleased = visible;
}

void LodReviewPanel::Start()
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    (void)scene;
    Engine::Rendering::GameViewRenderMode().store(-1);
    m_started = true;
    m_dragging = false;
    m_tabDown = (Engine::Core::ReadNativeKeyState(VK_TAB) & 0x8000) != 0;
    ShowPanel(startVisible);
}

void LodReviewPanel::UpdateSlider(LodCycle& cycle)
{
    const float top = float(std::clamp(cycle.maxLevel, 1, 3));
    auto* track = Find("Review: Slider");
    auto* button = track ? track->GetComponent<Engine::Components::UIButton>() : nullptr;
    if (button && m_visible)
    {
        // Drag: a press on the track takes the position until release, even
        // past its ends.
        if (button->IsPressed()) m_dragging = true;
        const bool mouseDown = (Engine::Core::ReadNativeKeyState(VK_LBUTTON) & 0x8000) != 0;
        if (m_dragging && !mouseDown) m_dragging = false;
        if (m_dragging)
        {
            float position = std::clamp(button->PointerPosition().x, 0.f, 1.f) * top;
            const float node = std::round(position);
            if (std::abs(position - node) < NodeSnap) position = node;
            cycle.SetPaused(true);
            cycle.SetPosition(position);
        }
        button->ConsumeClick();
    }
    // The handle and fill follow the cycle's position (set next Update when
    // dragging; the cycle's own when playing).
    const float share = std::clamp(cycle.Position() / top, 0.f, 1.f);
    if (auto* handle = Find("Review: Slider handle"))
        if (auto* layout = handle->GetComponent<Engine::Components::UIObject>())
        {
            layout->anchorMin.x = share;
            layout->anchorMax.x = share;
        }
    if (auto* fill = Find("Review: Slider fill"))
        if (auto* image = fill->GetComponent<Engine::Components::UIImage>())
            image->fillAmount = share;
}

void LodReviewPanel::Update()
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (!scene) return;
    // Tab: the panel (free cursor) or mouse-look.
    const bool tab = (Engine::Core::ReadNativeKeyState(VK_TAB) & 0x8000) != 0;
    if (tab && !m_tabDown) ShowPanel(!m_visible);
    m_tabDown = tab;

    for (const auto& button : RenderButtons)
        if (Clicked(button.action))
            Engine::Rendering::GameViewRenderMode().store(button.mode == Mode::Lit ? -1 : int(button.mode));

    auto* cycle = Cycle();
    if (cycle)
    {
        if (Clicked("Pause")) cycle->SetPaused(!cycle->IsPaused());
        if (Clicked("Restart")) { cycle->Restart(); cycle->SetPaused(false); }
        if (Clicked("Back")) cycle->Step(-1.0);
        if (Clicked("Forward")) cycle->Step(1.0);
        if (Clicked("Slower")) cycle->sweepSeconds = std::min(600.f, cycle->sweepSeconds * 1.5f);
        if (Clicked("Faster")) cycle->sweepSeconds = std::max(2.f, cycle->sweepSeconds / 1.5f);
        if (Clicked("Objects")) cycle->cycleObjects = !cycle->cycleObjects;
        if (Clicked("Terrain")) cycle->cycleTerrain = !cycle->cycleTerrain;
        UpdateSlider(*cycle);
        SetText("Review: Pause label", cycle->IsPaused() ? "Resume" : "Pause");
        SetText("Review: Objects label", cycle->cycleObjects ? "Objects: review" : "Objects: authored");
        SetText("Review: Terrain label", cycle->cycleTerrain ? "Terrain: review" : "Terrain: authored");
    }

    char status[256];
    if (cycle)
    {
        const float position = cycle->Position();
        const int below = int(std::floor(position + 1.e-4f));
        const float progress = position - float(below);
        char where[64];
        if (progress < 1.e-3f) std::snprintf(where, sizeof(where), "LOD %d", below);
        else std::snprintf(where, sizeof(where), "LOD %d -> %d, %.0f%%", below, below + 1, progress * 100.f);
        char terrain[24];
        if (cycle->TerrainLevel() < 0) std::snprintf(terrain, sizeof(terrain), "authored");
        else std::snprintf(terrain, sizeof(terrain), "level %d", cycle->TerrainLevel());
        std::snprintf(status, sizeof(status),
            "%s   Terrain %s   Sweep %.0f s%s   View: %s   (Tab: %s)",
            where, terrain, cycle->sweepSeconds, cycle->IsPaused() ? "   PAUSED" : "",
            ModeName(CurrentMode()), m_visible ? "mouse look" : "panel");
    }
    else
        std::snprintf(status, sizeof(status), "No LodCycle on '%s'   View: %s",
            cycleObjectName.c_str(), ModeName(CurrentMode()));
    SetText("Review: Status", status);
}

void LodReviewPanel::Disabled()
{
    if (!m_started) return;
    m_started = false;
    Engine::Rendering::GameViewRenderMode().store(-1);
    auto* camera = Find(cameraObjectName);
    if (auto* controller = camera ? camera->GetComponent<FirstPersonController>() : nullptr)
        controller->pointerReleased = false;
    if (auto* panel = Find(panelObjectName)) panel->enabled = true;
}

bool LodReviewPanel::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = false;
    char name[128];
    std::snprintf(name, sizeof(name), "%s", cameraObjectName.c_str());
    if (ui.InputText("Camera object", name, sizeof(name))) { cameraObjectName = name; changed = true; }
    std::snprintf(name, sizeof(name), "%s", cycleObjectName.c_str());
    if (ui.InputText("LodCycle object", name, sizeof(name))) { cycleObjectName = name; changed = true; }
    std::snprintf(name, sizeof(name), "%s", panelObjectName.c_str());
    if (ui.InputText("Panel object", name, sizeof(name))) { panelObjectName = name; changed = true; }
    changed |= ui.Checkbox("Start visible", &startVisible);
    ui.Tooltip("Show the panel (cursor free, WASD moves) when Play starts; Tab toggles it and mouse-look.");
    return changed;
}
