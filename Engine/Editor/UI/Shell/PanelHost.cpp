#include "pch.h"
#include "Core/Inspection/ComponentInspector.h"
#include "Editor/UI/Shell/PanelHost.h"
#include "Editor/State/EditorState.h"
#include "Editor/GameBuildManager.h"
#include "Editor/UI/Shell/PlaybackControls.h"
#include "Editor/Core/View/IEditorPanel.h"
#include "Editor/Core/View/View.h"
#include "Editor/Core/View/ViewFactory.h"
#include "Editor/Core/View/Views/PreferencesView.h"
#include "Editor/Core/View/Views/HierarchyView.h"
#include "Editor/Core/View/Views/PropertiesView.h"
#include "Editor/Core/View/Views/SceneView.h"
#include "Editor/Core/View/Views/AssetsExplorerView.h"
#include "Editor/Core/View/Views/PerformanceView.h"
#include "Core/Component.h"
#include "Core/Components/Terrain/Volume/VolumeTerrain.h"
#include "Core/Scene/Scene.h"
#include "Core/UI/Gui/Gui.h"
#include <cstdio>

namespace Engine::Editor
{
namespace
{
constexpr GuiWindowFlags ToolbarWindowFlags = GuiWindowFlags_NoTitleBar |
    GuiWindowFlags_NoMove | GuiWindowFlags_NoResize |
    GuiWindowFlags_NoSavedSettings | GuiWindowFlags_NoDocking |
    GuiWindowFlags_NoScrollbar | GuiWindowFlags_NoScrollWithMouse;

enum class TransportIcon { Play, Pause, Stop };

bool TransportButton(const char* id, TransportIcon icon)
{
    const float px = Gui::Scale();
    const bool clicked = Gui::Button(id, Gui::Px(GuiVec2(28.f, 20.f)));
    const GuiVec2 min = Gui::GetItemRectMin();
    const GuiVec2 max = Gui::GetItemRectMax();
    const GuiVec2 center((min.x + max.x) * .5f, (min.y + max.y) * .5f);
    GuiDrawList* drawList = Gui::GetWindowDrawList();
    const GuiU32 color = Gui::GetColorU32(GuiCol_Text);
    switch (icon)
    {
    case TransportIcon::Play:
        drawList->AddTriangleFilled(
            GuiVec2(center.x - 4.f * px, center.y - 5.f * px),
            GuiVec2(center.x - 4.f * px, center.y + 5.f * px),
            GuiVec2(center.x + 5.f * px, center.y), color);
        break;
    case TransportIcon::Pause:
        drawList->AddRectFilled(
            GuiVec2(center.x - 5.f * px, center.y - 5.f * px),
            GuiVec2(center.x - 2.f * px, center.y + 5.f * px), color);
        drawList->AddRectFilled(
            GuiVec2(center.x + 2.f * px, center.y - 5.f * px),
            GuiVec2(center.x + 5.f * px, center.y + 5.f * px), color);
        break;
    case TransportIcon::Stop:
        drawList->AddRectFilled(
            GuiVec2(center.x - 5.f * px, center.y - 5.f * px),
            GuiVec2(center.x + 5.f * px, center.y + 5.f * px), color);
        break;
    }
    return clicked;
}

constexpr int ToolbarSectionCount = 9;
constexpr int PlaybackSection = 8;

struct ToolbarLayout
{
    float widths[ToolbarSectionCount]{126.f, 100.f, 150.f, 150.f, 176.f, 176.f, 100.f, 220.f, 120.f};
    bool sized[ToolbarSectionCount]{};
    int order[ToolbarSectionCount]{0, 1, 2, 4, 3, 7, 5, 6, PlaybackSection};
    int side[ToolbarSectionCount]{0, 0, 0, 1, 0, 1, 1, 1, 2}; // left, right, center
    int floatMode[ToolbarSectionCount]{0, 0, 0, 0, 0, 0, 0, 0, 1};
};

ToolbarLayout g_toolbarLayout;

struct PanelVisibility
{
    bool performanceOpen = false;
    bool performanceSaved = false;
    std::string lastFocusedWindow;
    bool focusSaved = false;
    bool restoreFocusPending = false;
};

PanelVisibility g_panelVisibility;

void SavePanelVisibility(bool open)
{
    if (g_panelVisibility.performanceOpen == open &&
        g_panelVisibility.performanceSaved)
        return;
    g_panelVisibility.performanceOpen = open;
    g_panelVisibility.performanceSaved = true;
    Gui::MarkSettingsDirty();
    // Debugger Stop can terminate the process before the UI's periodic save.
    Gui::SaveSettings();
}

void SaveLastFocusedWindow(const char* title)
{
    if (!title || !title[0]) return;
    if (g_panelVisibility.focusSaved &&
        g_panelVisibility.lastFocusedWindow == title)
        return;
    g_panelVisibility.lastFocusedWindow = title;
    g_panelVisibility.focusSaved = true;
    Gui::MarkSettingsDirty();
    // Debugger Stop can terminate the process before the UI's periodic save.
    Gui::SaveSettings();
}

template<class T>
std::vector<T> ReadToolbarValues(const char* line, const char* prefix)
{
    if (std::strncmp(line, prefix, std::strlen(prefix)) != 0) return {};
    std::string values(line + std::strlen(prefix));
    std::replace(values.begin(), values.end(), ',', ' ');
    std::istringstream input(values);
    std::vector<T> result;
    T value;
    while (input >> value) result.push_back(value);
    if (!input.eof() || result.size() < 7 || result.size() > ToolbarSectionCount)
        return {};
    return result;
}

void ReadToolbarSettings(ToolbarLayout& layout, const char* line)
{
    const auto order = ReadToolbarValues<int>(line, "Order=");
    if (!order.empty())
    {
        bool seen[ToolbarSectionCount]{};
        for (int index : order)
        {
            if (index < 0 || index >= static_cast<int>(order.size()) || seen[index]) return;
            seen[index] = true;
        }
        for (size_t i = 0; i < order.size(); ++i) layout.order[i] = order[i];
        // Preserve older layouts and append sections introduced since then.
        for (size_t i = order.size(); i < ToolbarSectionCount; ++i)
            layout.order[i] = static_cast<int>(i);
        return;
    }
    const auto side = ReadToolbarValues<int>(line, "Side=");
    if (!side.empty())
    {
        for (int value : side) if (value < 0 || value > 2) return;
        for (size_t i = 0; i < side.size(); ++i) layout.side[i] = side[i];
        return;
    }
    const auto alignment = ReadToolbarValues<int>(line, "Float=");
    if (!alignment.empty())
    {
        for (int value : alignment) if (value < 0 || value > 2) return;
        for (size_t i = 0; i < alignment.size(); ++i) layout.floatMode[i] = alignment[i];
        return;
    }
    const auto widths = ReadToolbarValues<float>(line, "Widths=");
    if (!widths.empty())
    {
        for (float value : widths)
            if (!std::isfinite(value) || value < 32.f || value > 10000.f) return;
        for (size_t i = 0; i < widths.size(); ++i) layout.widths[i] = widths[i];
        return;
    }
    const auto sized = ReadToolbarValues<int>(line, "Sized=");
    for (size_t i = 0; i < sized.size(); ++i) layout.sized[i] = sized[i] == 1;
}

void WriteToolbarSettings(const ToolbarLayout& layout, std::string& output)
{
    const auto write = [&](const char* name, const auto& values)
    {
        output += std::string(name) + "=";
        for (int i = 0; i < ToolbarSectionCount; ++i)
        {
            char value[32];
            std::snprintf(value, sizeof(value), i ? ",%g" : "%g", static_cast<double>(values[i]));
            output += value;
        }
        output += "\n";
    };
    write("Order", layout.order);
    write("Side", layout.side);
    write("Float", layout.floatMode);
    write("Widths", layout.widths);
    write("Sized", layout.sized);
}

void PushCompactPanelStyle(bool tree)
{
    const GuiStyle& style = Gui::GetStyle();
    Gui::PushStyleVar(GuiStyleVar_FramePadding, GuiVec2(4.f, 2.f));
    Gui::PushStyleVar(GuiStyleVar_ItemSpacing,
        GuiVec2(style.ItemSpacing.x, 3.f));
    if (tree)
        Gui::PushStyleVar(GuiStyleVar_IndentSpacing, 13.f);
}

void PopCompactPanelStyle(bool tree)
{
    Gui::PopStyleVar(tree ? 3 : 2);
}
}

void PanelHost::ResetToolbarLayout()
{
    g_toolbarLayout = ToolbarLayout{};
    Gui::MarkSettingsDirty();
}

void PanelHost::RegisterToolbarSettings()
{
    Gui::AddSettings({ "Toolbar", "Main", [] { g_toolbarLayout = {}; },
        [](const char* line) { ReadToolbarSettings(g_toolbarLayout, line); },
        [](std::string& text) { WriteToolbarSettings(g_toolbarLayout, text); } });

    g_panelVisibility = {};
    Gui::AddSettings({ "EditorPanels", "Visibility", [] { g_panelVisibility = {}; },
        [](const char* line)
        {
            int value = -1;
            if (sscanf_s(line, "Performance=%d", &value) == 1 && (value == 0 || value == 1))
            {
                g_panelVisibility.performanceOpen = value != 0;
                g_panelVisibility.performanceSaved = true;
            }
            constexpr char lastFocusedPrefix[] = "LastFocused=";
            constexpr size_t lastFocusedPrefixLength = sizeof(lastFocusedPrefix) - 1;
            if (std::strncmp(line, lastFocusedPrefix, lastFocusedPrefixLength) == 0)
            {
                g_panelVisibility.lastFocusedWindow = line + lastFocusedPrefixLength;
                g_panelVisibility.focusSaved = true;
                g_panelVisibility.restoreFocusPending = !g_panelVisibility.lastFocusedWindow.empty();
            }
        },
        [](std::string& text)
        {
            text += "Performance=" + std::to_string(g_panelVisibility.performanceOpen ? 1 : 0) +
                "\nLastFocused=" + g_panelVisibility.lastFocusedWindow + "\n";
        } });
}

void PanelHost::ReserveToolbar(EditorState& state)
{
    Gui::PushStyleVar(GuiStyleVar_WindowPadding, Gui::Px(GuiVec2(6.f, 4.f)));
    Gui::BeginToolbar("##EditorToolbar", state.GetGlobalToolbarHeight(), ToolbarWindowFlags);
    Gui::End();
    Gui::PopStyleVar();
}

void PanelHost::DrawToolbar(EditorState& state, PlayState playState,
    GameBuildManager* buildManager)
{
    struct Timer
    {
        double& output;
        std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
        ~Timer() { output += std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count(); }
    } toolbarTimer{state.GetToolbarTimings().totalMilliseconds};
    const float px = Gui::Scale();
    Gui::PushStyleVar(GuiStyleVar_WindowPadding, Gui::Px(GuiVec2(6.f, 4.f)));
    if (Gui::Begin("##EditorToolbar", nullptr, ToolbarWindowFlags))
    {
        Gui::PushStyleVar(GuiStyleVar_FramePadding, Gui::Px(GuiVec2(4.f, 2.f)));
        const GuiVec2 cursor = Gui::GetCursorScreenPos();
        const GuiVec2 origin(cursor.x, cursor.y + 2.f * px);
        const float available = Gui::GetContentRegionAvail().x;
        auto& sectionWidths = g_toolbarLayout.widths;
        auto& sectionSized = g_toolbarLayout.sized;
        auto& sectionOrder = g_toolbarLayout.order;
        auto& sectionSide = g_toolbarLayout.side;
        auto& sectionFloat = g_toolbarLayout.floatMode;
        static int draggingSection = -1;
        static int dragMode = 0; // 1: resize with Shift, 2: reorder
        static GuiVec2 dragStart{};
        const char* names[]{ "File", "Edit",
            state.IsAnimationEditorFocused() ? "Keys" : "Mode",
            state.IsAnimationEditorFocused() ? "Pose" : "Tools",
            "Transform", "View", "Prefab", "Paint", "Playback" };
        static const EditorState::ToolbarSection sections[]{
            EditorState::ToolbarSection::File,
            EditorState::ToolbarSection::Edit,
            EditorState::ToolbarSection::Mode,
            EditorState::ToolbarSection::Tools,
            EditorState::ToolbarSection::Transform,
            EditorState::ToolbarSection::View,
            EditorState::ToolbarSection::Prefab,
            EditorState::ToolbarSection::Paint };
        const auto hasSection = [&](int index)
        { return index == PlaybackSection ? state.GetToolbarVisibility().playControls : state.HasToolbarSection(sections[index]); };
        const auto minimumWidth = [&](int index)
        { return index == PlaybackSection ? 112.f * px + Gui::GetStyle().ItemSpacing.x : state.GetToolbarSectionMinimumWidth(sections[index]); };
        const auto preferredWidth = [&](int index)
        { return index == PlaybackSection ? minimumWidth(index) : state.GetToolbarSectionPreferredWidth(sections[index]); };
        const auto drawSection = [&](int index, bool singleRow, bool* overflow)
        {
            ++state.GetToolbarTimings().sectionDraws[static_cast<size_t>(index)];
            Timer sectionTimer{state.GetToolbarTimings().sectionMilliseconds[static_cast<size_t>(index)]};
            if (index != PlaybackSection)
            {
                state.DrawGlobalToolbar(m_ui, sections[index], singleRow, overflow);
                return;
            }
            if (singleRow)
            {
                const float controlsWidth = 56.f * px + Gui::GetStyle().ItemSpacing.x;
                // Balance the right-hand grip so the buttons themselves are
                // centered in the section, including its default center slot.
                Gui::SetCursorPosX(Gui::GetCursorPosX() +
                    std::max(0.f, (Gui::GetContentRegionAvail().x - controlsWidth) * .5f + 8.f * px));
            }
            const PlaybackControls playback(state, playState, buildManager);
            Gui::BeginDisabled(!playback.CanToggle());
            if (TransportButton("##ToolbarPlayPause", playback.ShowsPause() ? TransportIcon::Pause : TransportIcon::Play))
                playback.Toggle();
            Gui::EndDisabled();
            if (Gui::IsItemHovered(GuiHoveredFlags_AllowWhenDisabled))
                Gui::SetTooltip("%s", playback.ToggleLabel());
            Gui::SameLine();
            Gui::BeginDisabled(!playback.CanStop());
            if (TransportButton("##ToolbarStop", TransportIcon::Stop)) playback.Stop();
            Gui::EndDisabled();
            if (Gui::IsItemHovered(GuiHoveredFlags_AllowWhenDisabled))
                Gui::SetTooltip("%s", playback.StopLabel());
        };
        float centerWidth = 0.f;
        for (int index = 0; index < ToolbarSectionCount; ++index)
            if (sectionSide[index] == 2 && hasSection(index))
                centerWidth += std::max(minimumWidth(index),
                    sectionSized[index] ? sectionWidths[index] * px : preferredWidth(index));
        centerWidth = std::min(centerWidth, available * .5f);
        const float sideRegionWidth = std::max(0.f, (available - centerWidth) * .5f - 5.f * px);
        const float regionWidths[3]{sideRegionWidth, sideRegionWidth, centerWidth};
        const float regionPositions[3]{origin.x, origin.x + available - sideRegionWidth,
            origin.x + (available - centerWidth) * .5f};
        struct SectionRect { int index; float x; float width; };
        SectionRect sectionRects[3][ToolbarSectionCount]{};
        int rectCounts[3]{};
        int visualOrder[ToolbarSectionCount]{};
        int visualCount = 0;
        for (int side : {0, 2, 1})
            for (int alignment = 0; alignment < 3; ++alignment)
                for (int position = 0; position < ToolbarSectionCount; ++position)
                {
                    const int index = sectionOrder[position];
                    if (sectionSide[index] == side &&
                        sectionFloat[index] == alignment &&
                        hasSection(index))
                        visualOrder[visualCount++] = index;
                }
        const auto swapWithNeighbor = [&](int index, int direction)
        {
            int visualPosition = 0;
            while (visualPosition < visualCount &&
                visualOrder[visualPosition] != index) ++visualPosition;
            const int neighborPosition = visualPosition + direction;
            if (neighborPosition < 0 || neighborPosition >= visualCount)
                return false;
            const int neighbor = visualOrder[neighborPosition];
            int orderPosition = 0;
            int neighborOrderPosition = 0;
            for (int position = 0; position < ToolbarSectionCount; ++position)
            {
                if (sectionOrder[position] == index) orderPosition = position;
                if (sectionOrder[position] == neighbor)
                    neighborOrderPosition = position;
            }
            std::swap(sectionOrder[orderPosition],
                sectionOrder[neighborOrderPosition]);
            std::swap(sectionSide[index], sectionSide[neighbor]);
            std::swap(sectionFloat[index], sectionFloat[neighbor]);
            Gui::MarkSettingsDirty();
            return true;
        };
        const auto moveToEdge = [&](int index, int side)
        {
            int reordered[ToolbarSectionCount]{};
            int next = 0;
            if (side == 0) reordered[next++] = index;
            for (int position = 0; position < ToolbarSectionCount; ++position)
                if (sectionOrder[position] != index)
                    reordered[next++] = sectionOrder[position];
            if (side == 1) reordered[next++] = index;
            for (int position = 0; position < ToolbarSectionCount; ++position)
                sectionOrder[position] = reordered[position];
            sectionSide[index] = side;
            sectionFloat[index] = side == 0 ? 0 : 2;
            Gui::MarkSettingsDirty();
        };
        const auto drawSide = [&](const int* indices, int count, float x,
            float sideSpan, int side)
        {
            if (!count) return 0.f;
            // A group's span follows its requested widths. Resizing must be
            // allowed to grow beyond that span into the containing region.
            const float resizeLimit = regionWidths[side];
            float minimums[ToolbarSectionCount]{};
            float minimumTotal = 0.f;
            for (int i = 0; i < count; ++i)
            {
                minimums[i] = minimumWidth(indices[i]);
                minimumTotal += minimums[i];
            }
            float allocated[ToolbarSectionCount]{};
            float remaining = sideSpan;
            float remainingMinimum = minimumTotal;
            for (int i = 0; i < count; ++i)
            {
                remainingMinimum -= minimums[i];
                const int index = indices[i];
                const float preferred = std::max(minimums[i],
                    sectionSized[index] ? sectionWidths[index] * px :
                        preferredWidth(index));
                allocated[i] = sideSpan >= minimumTotal
                    ? std::min(preferred, remaining - remainingMinimum)
                    : sideSpan * minimums[i] / minimumTotal;
                remaining -= allocated[i];
            }
            float cursor = x;
            for (int i = 0; i < count; ++i)
            {
                const int index = indices[i];
                const float width = allocated[i];
                if (width < 32.f * px) { cursor += width; continue; }
                sectionRects[side][rectCounts[side]++] = {index, cursor, width};
                Gui::PushID(index);
                GuiVec4 sectionColor = Gui::GetStyleColorVec4(GuiCol_FrameBg);
                sectionColor.w *= .55f;
                Gui::GetWindowDrawList()->AddRectFilled(
                    GuiVec2(cursor + 5.f * px, origin.y - 1.f * px),
                    GuiVec2(cursor + width - 3.f * px, origin.y + 25.f * px),
                    Gui::GetColorU32(sectionColor), 5.f * px);
                if (i)
                    Gui::GetWindowDrawList()->AddLine(
                        GuiVec2(cursor + 2.f * px, origin.y + 2.f * px),
                        GuiVec2(cursor + 2.f * px, origin.y + 21.f * px),
                        Gui::GetColorU32(GuiCol_Separator));
                Gui::SetCursorScreenPos(GuiVec2(cursor + 7.f * px, origin.y));
                const float contentWidth = std::max(1.f, width - 30.f * px);
                bool overflow = false;
                Gui::PushStyleVar(GuiStyleVar_WindowPadding, Gui::Px(GuiVec2(1.f, 1.f)));
                if (Gui::BeginChild("SectionContents", GuiVec2(contentWidth, 23.f * px),
                    false, GuiWindowFlags_NoScrollbar |
                        GuiWindowFlags_NoScrollWithMouse))
                    drawSection(index, true, &overflow);
                Gui::EndChild();
                Gui::PopStyleVar();
                // Beside the buttons; above the overflow arrow when there is one.
                const GuiVec2 gripMin(cursor + width - 22.f * px, origin.y + (overflow ? 1.f : 6.f) * px);
                Gui::SetCursorScreenPos(gripMin);
                Gui::InvisibleButton("SectionGrip", Gui::Px(GuiVec2(16.f, 11.f)));
                const bool gripHovered = Gui::IsItemHovered();
                const bool gripActive = Gui::IsItemActive();
                const bool gripActivated = Gui::IsItemActivated();
                Gui::OpenPopupOnItemClick("SectionPlacementMenu",
                    GuiPopupFlags_MouseButtonRight);
                if (Gui::BeginPopup("SectionPlacementMenu"))
                {
                    int visualPosition = 0;
                    while (visualPosition < visualCount &&
                        visualOrder[visualPosition] != index) ++visualPosition;
                    Gui::BeginDisabled(visualPosition == 0 ||
                        visualPosition == visualCount);
                    if (Gui::ArrowButton("##MoveSectionLeft", GuiDir_Left))
                    {
                        swapWithNeighbor(index, -1);
                        Gui::CloseCurrentPopup();
                    }
                    if (Gui::IsItemHovered(GuiHoveredFlags_AllowWhenDisabled))
                        Gui::SetTooltip("Swap with previous section");
                    Gui::EndDisabled();
                    Gui::SameLine();
                    Gui::BeginDisabled(visualPosition + 1 >= visualCount);
                    if (Gui::ArrowButton("##MoveSectionRight", GuiDir_Right))
                    {
                        swapWithNeighbor(index, 1);
                        Gui::CloseCurrentPopup();
                    }
                    if (Gui::IsItemHovered(GuiHoveredFlags_AllowWhenDisabled))
                        Gui::SetTooltip("Swap with next section");
                    Gui::EndDisabled();
                    Gui::Separator();
                    if (Gui::MenuItem("Move to left edge"))
                        moveToEdge(index, 0);
                    if (Gui::MenuItem("Move to right edge"))
                        moveToEdge(index, 1);
                    if (Gui::MenuItem("Move to toolbar center"))
                    {
                        sectionSide[index] = 2;
                        sectionFloat[index] = 1;
                        Gui::MarkSettingsDirty();
                    }
                    Gui::Separator();
                    if (Gui::MenuItem("Reset toolbar layout"))
                        ResetToolbarLayout();
                    Gui::EndPopup();
                }
                if (gripActivated)
                {
                    draggingSection = index;
                    dragMode = Gui::GetIO().KeyShift ? 1 : 0;
                    dragStart = Gui::GetIO().MousePos;
                }
                if (gripActive && draggingSection == index)
                {
                    const GuiVec2 mouse = Gui::GetIO().MousePos;
                    const float dx = mouse.x - dragStart.x;
                    const float dy = mouse.y - dragStart.y;
                    if (!dragMode)
                    {
                        if (std::abs(dx) > 4.f || std::abs(dy) > 4.f)
                            dragMode = 2;
                    }
                    if (dragMode == 1)
                    {
                        const float nextWidth = std::clamp(
                            allocated[i] + Gui::GetIO().MouseDelta.x,
                            minimums[i], std::max(minimums[i], resizeLimit)) / px;
                        if (nextWidth != sectionWidths[index] ||
                            !sectionSized[index])
                        {
                            sectionWidths[index] = nextWidth;
                            sectionSized[index] = true;
                            Gui::MarkSettingsDirty();
                        }
                    }
                }
                if (gripHovered || gripActive)
                {
                    Gui::SetMouseCursor(dragMode == 1
                        ? GuiMouseCursor_ResizeEW : GuiMouseCursor_ResizeAll);
                    if (gripHovered && !gripActive)
                        Gui::SetTooltip("%s: drag to move; drag right divider to resize; right-click for options",
                            names[index]);
                }
                const GuiU32 dotColor = Gui::GetColorU32(gripHovered || gripActive
                    ? GuiCol_Text : GuiCol_TextDisabled);
                for (int row = 0; row < 3; ++row)
                    for (int column = 0; column < 2; ++column)
                        Gui::GetWindowDrawList()->AddCircleFilled(
                            GuiVec2(gripMin.x + 5.f * px + column * 6.f * px,
                                gripMin.y + 2.f * px + row * 3.f * px), px, dotColor);
                Gui::SetCursorScreenPos(GuiVec2(cursor + width - 6.f * px,
                    origin.y + 1.f * px));
                Gui::InvisibleButton("SectionResize", Gui::Px(GuiVec2(6.f, 22.f)));
                const bool resizeHovered = Gui::IsItemHovered();
                const bool resizeActive = Gui::IsItemActive();
                if (resizeHovered || resizeActive)
                {
                    Gui::SetMouseCursor(GuiMouseCursor_ResizeEW);
                    if (resizeHovered && !resizeActive)
                        Gui::SetTooltip("Drag to resize %s", names[index]);
                }
                if (resizeActive && Gui::GetIO().MouseDelta.x != 0.f)
                {
                    sectionWidths[index] = std::clamp(
                        allocated[i] + Gui::GetIO().MouseDelta.x,
                        minimums[i], std::max(minimums[i], resizeLimit)) / px;
                    sectionSized[index] = true;
                    Gui::MarkSettingsDirty();
                }
                Gui::GetWindowDrawList()->AddLine(
                    GuiVec2(cursor + width - 3.f * px, origin.y + 5.f * px),
                    GuiVec2(cursor + width - 3.f * px, origin.y + 19.f * px),
                    Gui::GetColorU32(resizeHovered || resizeActive
                        ? GuiCol_Text : GuiCol_Separator));
                if (overflow)
                {
                    Gui::SetCursorScreenPos(GuiVec2(cursor + width - 22.f * px,
                        origin.y + 13.f * px));
                    if (Gui::InvisibleButton("SectionToolsButton",
                        Gui::Px(GuiVec2(16.f, 9.f))))
                        Gui::OpenPopup("SectionTools");
                    const GuiVec2 minimum = Gui::GetItemRectMin();
                    if (Gui::IsItemHovered())
                    {
                        Gui::GetWindowDrawList()->AddRectFilled(minimum,
                            Gui::GetItemRectMax(),
                            Gui::GetColorU32(GuiCol_ButtonHovered), 3.f);
                        Gui::SetTooltip("More %s tools", names[index]);
                    }
                    Gui::GetWindowDrawList()->AddTriangleFilled(
                        GuiVec2(minimum.x + 4.f * px, minimum.y + 3.f * px),
                        GuiVec2(minimum.x + 12.f * px, minimum.y + 3.f * px),
                        GuiVec2(minimum.x + 8.f * px, minimum.y + 6.f * px),
                        Gui::GetColorU32(GuiCol_Text));
                }
                if (Gui::IsPopupOpen("SectionTools"))
                    Gui::SetNextWindowSize(Gui::Px(GuiVec2(index == 3 ? 540.f :
                        index == 6 ? 480.f : 360.f, 0.f)), GuiCond_Appearing);
                if (Gui::BeginPopup("SectionTools"))
                {
                    Gui::TextUnformatted(names[index]);
                    Gui::Separator();
                    drawSection(index, false, nullptr);
                    Gui::EndPopup();
                }
                Gui::PopID();
                cursor += width;
            }
            return cursor - x;
        };
        int groups[3][3][ToolbarSectionCount]{};
        int groupCounts[3][3]{};
        for (int position = 0; position < ToolbarSectionCount; ++position)
        {
            const int index = sectionOrder[position];
            if (hasSection(index))
                groups[sectionSide[index]][sectionFloat[index]]
                    [groupCounts[sectionSide[index]][sectionFloat[index]]++] = index;
        }
        const auto drawFittingSide = [&](const int* indices, int count,
            float x, float span, int side, int alignment)
        {
            const float overflowWidth = 30.f * px;
            const auto fittingCount = [&](float width)
            {
                float used = 0.f;
                int visible = 0;
                for (; visible < count; ++visible)
                {
                    const float minimum = minimumWidth(indices[visible]);
                    if (used + minimum > width) break;
                    used += minimum;
                }
                return visible;
            };
            int visible = fittingCount(span);
            if (visible < count)
                visible = fittingCount(std::max(0.f, span - overflowWidth));
            const bool hasOverflow = visible < count;
            const float contentSpan = std::max(0.f,
                span - (hasOverflow ? overflowWidth : 0.f));
            const float usedWidth = drawSide(indices, visible, x,
                contentSpan, side);
            if (!hasOverflow) return;

            Gui::PushID(side * 3 + alignment);
            const float overflowX = alignment == 0
                ? x + usedWidth + 3.f * px : x + span - 27.f * px;
            Gui::SetCursorScreenPos(GuiVec2(overflowX, origin.y + 1.f * px));
            if (Gui::Button("##HiddenToolbarSections", Gui::Px(GuiVec2(24.f, 20.f))))
                Gui::OpenPopup("HiddenToolbarSections");
            const GuiVec2 min = Gui::GetItemRectMin();
            Gui::GetWindowDrawList()->AddText(GuiVec2(min.x + 6.f * px, min.y + 2.f * px),
                Gui::GetColorU32(GuiCol_Text), "...");
            if (Gui::IsItemHovered())
                Gui::SetTooltip("More toolbar tools");
            if (Gui::BeginPopup("HiddenToolbarSections"))
            {
                for (int i = visible; i < count; ++i)
                {
                    const int index = indices[i];
                    Gui::PushID(index);
                    if (i != visible) Gui::Separator();
                    Gui::TextUnformatted(names[index]);
                    drawSection(index, false, nullptr);
                    Gui::PopID();
                }
                Gui::EndPopup();
            }
            Gui::PopID();
        };
        for (int side : {0, 2, 1})
        {
            const float regionX = regionPositions[side];
            const float sideWidth = regionWidths[side];
            float desired[3]{};
            float minimums[3]{};
            float totalDesired = 0.f;
            float totalMinimum = 0.f;
            for (int alignment = 0; alignment < 3; ++alignment)
            {
                for (int i = 0; i < groupCounts[side][alignment]; ++i)
                {
                    const int index = groups[side][alignment][i];
                    const float minimum =
                        minimumWidth(index);
                    minimums[alignment] += minimum;
                    desired[alignment] += std::max(minimum,
                        sectionSized[index] ? sectionWidths[index] * px :
                            preferredWidth(index));
                }
                totalDesired += desired[alignment];
                totalMinimum += minimums[alignment];
            }
            float widths[3]{};
            if (totalDesired <= sideWidth)
                for (int alignment = 0; alignment < 3; ++alignment)
                    widths[alignment] = desired[alignment];
            else if (totalMinimum <= sideWidth)
            {
                const float extra = totalDesired - totalMinimum;
                const float scale = extra > 0.f
                    ? (sideWidth - totalMinimum) / extra : 0.f;
                for (int alignment = 0; alignment < 3; ++alignment)
                    widths[alignment] = minimums[alignment] +
                        (desired[alignment] - minimums[alignment]) * scale;
            }
            else if (totalMinimum > 0.f)
                for (int alignment = 0; alignment < 3; ++alignment)
                    widths[alignment] = sideWidth *
                        minimums[alignment] / totalMinimum;
            const float leftEnd = regionX + widths[0];
            const float rightStart = regionX + sideWidth - widths[2];
            const float middleX = std::clamp(
                regionX + (sideWidth - widths[1]) * .5f,
                leftEnd, std::max(leftEnd, rightStart - widths[1]));
            const float positions[3]{ regionX, middleX, rightStart };
            for (int alignment = 0; alignment < 3; ++alignment)
                if (groupCounts[side][alignment])
                    drawFittingSide(groups[side][alignment],
                        groupCounts[side][alignment], positions[alignment],
                        widths[alignment], side, alignment);
        }
        if (draggingSection >= 0 && dragMode == 2)
        {
            const GuiVec2 mouse = Gui::GetIO().MousePos;
            const bool overToolbar = mouse.x >= origin.x &&
                mouse.x <= origin.x + available &&
                mouse.y >= origin.y - 4.f * px && mouse.y <= origin.y + 27.f * px;
            if (overToolbar)
            {
            const float centerDropWidth = std::max(centerWidth, 60.f * px);
            const int targetSide = std::abs(mouse.x - (origin.x + available * .5f)) < centerDropWidth * .5f
                ? 2 : mouse.x < origin.x + available * .5f ? 0 : 1;
            const float regionX = regionPositions[targetSide];
            const float sideWidth = std::max(1.f, regionWidths[targetSide]);
            const float hoverPosition = sideWidth > 0.f
                ? std::clamp((mouse.x - regionX) / sideWidth, 0.f, 1.f)
                : .5f;
            const int targetFloat = hoverPosition < 1.f / 3.f ? 0 :
                hoverPosition < 2.f / 3.f ? 1 : 2;
            SectionRect candidates[ToolbarSectionCount]{};
            int candidateCount = 0;
            for (int i = 0; i < rectCounts[targetSide]; ++i)
                if (sectionRects[targetSide][i].index != draggingSection &&
                    sectionFloat[sectionRects[targetSide][i].index] == targetFloat)
                    candidates[candidateCount++] = sectionRects[targetSide][i];
            int slot = 0;
            while (slot < candidateCount && mouse.x >=
                candidates[slot].x + candidates[slot].width * .5f)
                ++slot;
            const float markerX = slot < candidateCount
                ? candidates[slot].x : candidateCount
                ? candidates[candidateCount - 1].x +
                    candidates[candidateCount - 1].width
                : regionX +
                    (targetFloat == 0 ? 0.f : targetFloat == 1
                        ? sideWidth * .5f : sideWidth);
            GuiDrawList* magnet = Gui::GetForegroundDrawList();
            const GuiU32 glow = Gui::GetColorU32(
                GuiVec4{.30f, .75f, 1.f, .25f});
            const GuiU32 ink = Gui::GetColorU32(GuiCol_CheckMark);
            magnet->AddLine(GuiVec2(markerX, origin.y - 2.f * px),
                GuiVec2(markerX, origin.y + 25.f * px), glow, 6.f * px);
            magnet->AddLine(GuiVec2(markerX, origin.y - 2.f * px),
                GuiVec2(markerX, origin.y + 25.f * px), ink, 2.f);
            magnet->AddLine(GuiVec2(markerX - 4.f * px, origin.y - 2.f * px),
                GuiVec2(markerX + 4.f * px, origin.y - 2.f * px), ink, 2.f);
            magnet->AddLine(GuiVec2(markerX - 4.f * px, origin.y + 25.f * px),
                GuiVec2(markerX + 4.f * px, origin.y + 25.f * px), ink, 2.f);
            Gui::SetTooltip("Drop %s: float %s", names[draggingSection],
                targetFloat == 0 ? "left" : targetFloat == 1 ? "center" : "right");
            if (Gui::IsMouseReleased(GuiMouseButton_Left))
            {
                const int before = slot < candidateCount
                    ? candidates[slot].index : -1;
                const int after = slot == candidateCount && candidateCount
                    ? candidates[candidateCount - 1].index : -1;
                int reordered[ToolbarSectionCount]{};
                int output = 0;
                bool inserted = false;
                for (int position = 0; position < ToolbarSectionCount; ++position)
                {
                    const int index = sectionOrder[position];
                    if (index == draggingSection) continue;
                    if (index == before && !inserted)
                    {
                        reordered[output++] = draggingSection;
                        inserted = true;
                    }
                    reordered[output++] = index;
                    if (index == after && !inserted)
                    {
                        reordered[output++] = draggingSection;
                        inserted = true;
                    }
                }
                if (!inserted) reordered[output++] = draggingSection;
                for (int position = 0; position < ToolbarSectionCount; ++position)
                    sectionOrder[position] = reordered[position];
                sectionSide[draggingSection] = targetSide;
                sectionFloat[draggingSection] = targetFloat;
                Gui::MarkSettingsDirty();
            }
            }
        }
        if (Gui::IsMouseReleased(GuiMouseButton_Left))
        {
            draggingSection = -1;
            dragMode = 0;
        }
        Gui::PopStyleVar();
    }
    Gui::End();
    Gui::PopStyleVar();
}

void PanelHost::Draw(EditorState& state)
{
    DrawPanels(state);
    DrawPreferences(state);
}

void PanelHost::DrawPanels(EditorState& state)
{
    // Inspectors that take a dragged multi-selection read it here.
    m_ui.SetEditorSelection(state.GetHierarchySelection());
    state.UpdateAnimationPlayback(Gui::GetIO().DeltaTime);
    // Here, not in the Scene View: the Game view shows this ground too while
    // the Scene View's tab is hidden.
    if (auto* scene = state.GetActiveDocumentScene())
        Engine::Components::VolumeTerrain::UpdateEditorStandalone(*scene);
    auto& panels = state.GetPanels();
    bool hasPerformance = false;
    for (const auto& panel : panels)
        hasPerformance |= dynamic_cast<PerformanceView*>(panel.get()) != nullptr;

    // Older layouts saved the window position but had no panel visibility entry.
    if (!g_panelVisibility.performanceSaved &&
        Gui::IsWindowKnown("Performance"))
        SavePanelVisibility(true);
    if (g_panelVisibility.performanceOpen && !hasPerformance)
        if (ViewFactory* factory = state.GetViewFactory())
            if (auto performance = factory->Create("Performance"))
                panels.push_back(std::move(performance));

    for (auto& panel : panels)
        if (panel)
        {
            // Closed but kept for the commands. The Performance panel still measures then, and hides itself.
            if (!panel->IsOpen() && panel->KeepWhenClosed() && !dynamic_cast<PerformanceView*>(panel.get())) continue;
            const bool compactTree = dynamic_cast<HierarchyView*>(panel.get()) ||
                dynamic_cast<AssetsExplorerView*>(panel.get());
            if (compactTree)
                PushCompactPanelStyle(true);
            if (panel->ConsumeDefaultDockPending())
                m_ui.DockWindowToArea(panel->GetTitle().c_str(),
                    panel->GetDefaultDockArea());
            const auto panelStart = std::chrono::steady_clock::now();
            panel->DrawPanel(m_ui);
            panel->SetLastUiDrawMilliseconds(std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - panelStart).count());
            if (dynamic_cast<PerformanceView*>(panel.get()))
                SavePanelVisibility(panel->IsOpen());
            if (compactTree)
                PopCompactPanelStyle(true);
        }

    if (g_panelVisibility.restoreFocusPending &&
        !g_panelVisibility.lastFocusedWindow.empty())
    {
        for (const auto& panel : panels)
        {
            if (!panel || !panel->IsOpen() ||
                panel->GetTitle() != g_panelVisibility.lastFocusedWindow)
                continue;
            m_ui.FocusWindow(g_panelVisibility.lastFocusedWindow.c_str());
            g_panelVisibility.restoreFocusPending = false;
            break;
        }
    }

    for (const auto& panel : panels)
        if (panel && panel->IsOpen() && Gui::IsWindowFocused(panel->GetTitle().c_str()))
        {
            SaveLastFocusedWindow(panel->GetTitle().c_str());
            break;
        }

    if (Engine::Core::ComponentInspector::HasReferencePick())
    {
        const bool confirmed = Gui::IsKeyPressed(GuiKey_Enter, false) ||
            Gui::IsKeyPressed(GuiKey_KeypadEnter, false);
        bool allowedFocus = !Gui::IsAnyWindowFocused();
        for (const auto& panel : panels)
        {
            if (!panel || (!dynamic_cast<HierarchyView*>(panel.get()) &&
                !dynamic_cast<PropertiesView*>(panel.get()) &&
                !dynamic_cast<SceneView*>(panel.get())))
                continue;
            if (Gui::IsWindowFocused(panel->GetTitle().c_str()))
            {
                allowedFocus = true;
                break;
            }
        }
        if (confirmed || !allowedFocus)
            Engine::Core::ComponentInspector::CancelReferencePick();
    }

    // Asset callbacks may request panels to be added. Apply those requests only
    // after traversal, because push_back can invalidate this vector's iterators.
    state.ProcessPendingPrefabStageOpen();
    state.ProcessPendingSceneAssetDocumentOpens();
    state.ProcessPendingAnimationDocumentOpens();
    state.ProcessPendingAssetDocumentOpens();

    // The prefab scene tab is its own document window. Shared hierarchy and
    // properties panels retarget based on focused document.
    state.HandlePrefabPanelClosures();
    state.HandleSceneAssetDocumentClosures();
    state.DrawAnimationCloseConfirmation(m_ui);
    state.HandleAnimationDocumentClosures();
    state.HandleAssetDocumentClosures();

    ViewFactory* factory = state.GetViewFactory();
    for (auto it = panels.begin(); it != panels.end();)
    {
        if (*it && ((*it)->IsOpen() || (*it)->KeepWhenClosed()))
        {
            ++it;
            continue;
        }

        if (*it && (*it)->NeedsRender())
            if (auto* view = dynamic_cast<View*>(it->get()); view && factory)
                factory->FreeSrvSlot(view->GetSrvSlotIndex());
        if (*it && factory)
            factory->NotifyPanelRemoved(it->get());
        it = panels.erase(it);
    }
}

void PanelHost::DrawPreferences(EditorState& state)
{
    PreferencesView* preferences = state.GetPreferences();
    if (!preferences) return;

    bool show = state.IsShowingPreferences();
    if (show)
    {
        PushCompactPanelStyle(false);
        preferences->DrawWindow(m_ui, show);
        PopCompactPanelStyle(false);
        state.SetShowPreferences(show);
    }
    preferences->SetOpen(show);
}
}
