#include "pch.h"
#include "Editor/UI/ImGui/ImGuiCommandPointer.h"

#include "Editor/Commands/CommandPointer.h"

#include "imgui.h"

namespace Engine::Editor
{
namespace
{
constexpr float Radius = 5.f, RingRadius = 18.f, TrailWidth = 2.f;

// The operating system window the position is in: each has its own foreground.
ImGuiViewport* ViewportAt(const CommandPointer::Point& position)
{
    for (ImGuiViewport* viewport : ImGui::GetPlatformIO().Viewports)
        if (viewport != ImGui::GetMainViewport() &&
            position.x >= viewport->Pos.x && position.x < viewport->Pos.x + viewport->Size.x &&
            position.y >= viewport->Pos.y && position.y < viewport->Pos.y + viewport->Size.y) return viewport;
    return ImGui::GetMainViewport();
}
}

void DrawCommandPointer(const CommandPointer& pointer)
{
    const auto now = CommandPointer::Clock::now();
    const float opacity = pointer.Opacity(now);
    if (opacity <= 0.f) return;
    const auto color = [opacity](float red, float green, float blue, float alpha)
    { return ImGui::GetColorU32(ImVec4(red, green, blue, alpha * opacity)); };
    const ImVec2 center{ pointer.Position().x, pointer.Position().y };
    ImDrawList* draw = ImGui::GetForegroundDrawList(ViewportAt(pointer.Position()));
    const auto& trail = pointer.Trail();
    for (size_t index = 1; index < trail.size(); ++index)
        draw->AddLine({ trail[index - 1].x, trail[index - 1].y }, { trail[index].x, trail[index].y },
            color(1.f, .15f, .15f, .6f), TrailWidth);
    if (const float ring = pointer.Ring(now); ring < 1.f)
        draw->AddCircle({ pointer.Pressed().x, pointer.Pressed().y }, Radius + (RingRadius - Radius) * ring,
            color(1.f, .15f, .15f, 1.f - ring), 0, 2.f);
    // The light edge keeps it visible on red and dark pictures.
    draw->AddCircleFilled(center, (pointer.IsDown() ? Radius - 1.f : Radius) + 1.5f, color(1.f, 1.f, 1.f, .85f));
    draw->AddCircleFilled(center, pointer.IsDown() ? Radius - 1.f : Radius,
        pointer.IsDown() ? color(.75f, 0.f, 0.f, 1.f) : color(1.f, .1f, .1f, 1.f));
}
}
