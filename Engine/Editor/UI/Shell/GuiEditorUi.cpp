#include "pch.h"
#include "Core/Platform/WinApi.h"
#include "Editor/Core/EditorExtensions.h"
#include "Editor/UI/Shell/GuiEditorUi.h"
#include "Editor/Core/View/IEditorPanel.h"
#include "Editor/Core/PrimitiveObjectFactory.h"
#include "Editor/Input/EditorKeyBindings.h"
#include "Core/UI/Gui/Gui.h"

namespace Engine::Editor
{
namespace
{
// Of the tabs over a view.
float ViewportTabWidth() { return Gui::Px(36.f); }

float ViewportToolsTop(const EditorUiVec2& minimum,
    const EditorUiVec2& maximum)
{
    const float viewportHeight = std::max(0.f, maximum.y - minimum.y);
    return minimum.y + std::min(Gui::Px(80.f), std::max(Gui::Px(8.f), viewportHeight * 0.22f));
}

struct InteractionAnimation
{
    float value = 0.f;
    int lastFrame = 0;
};

float AnimateInteraction(GuiID id, bool active, float speed = 14.f)
{
    static std::unordered_map<GuiID, InteractionAnimation> animations;
    static int lastCleanupFrame = -1;
    InteractionAnimation& animation = animations[id];
    animation.lastFrame = Gui::GetFrameCount();
    const float target = active ? 1.f : 0.f;
    const float blend = 1.f - std::exp(-speed * Gui::GetIO().DeltaTime);
    animation.value = Gui::Lerp(animation.value, target, blend);

    if ((Gui::GetFrameCount() % 240) == 0 &&
        lastCleanupFrame != Gui::GetFrameCount())
    {
        lastCleanupFrame = Gui::GetFrameCount();
        for (auto iterator = animations.begin(); iterator != animations.end();)
            if (iterator->second.lastFrame + 240 < Gui::GetFrameCount())
                iterator = animations.erase(iterator);
            else
                ++iterator;
    }
    return animation.value;
}

void DrawObjectIcon(GuiDrawList* draw, EditorUiObjectIcon icon,
    GuiVec2 center, float scale, GuiU32 color)
{
    const float radius = 5.5f * scale;
    const float line = Gui::Px(1.35f);
    switch (icon)
    {
    case EditorUiObjectIcon::Light:
        draw->AddCircle({ center.x, center.y - 1.5f * scale },
            3.1f * scale, color, 12, line);
        draw->AddLine({ center.x - 2.f * scale, center.y + 2.f * scale },
            { center.x + 2.f * scale, center.y + 2.f * scale }, color, line);
        draw->AddLine({ center.x - 1.5f * scale, center.y + 4.f * scale },
            { center.x + 1.5f * scale, center.y + 4.f * scale }, color, line);
        for (int ray = 0; ray < 5; ++ray)
        {
            const float angle = -2.75f + ray * 1.375f;
            const GuiVec2 direction{ std::cos(angle), std::sin(angle) };
            draw->AddLine({ center.x + direction.x * 4.5f * scale,
                            center.y - 1.5f * scale + direction.y * 4.5f * scale },
                { center.x + direction.x * 6.f * scale,
                  center.y - 1.5f * scale + direction.y * 6.f * scale }, color, line);
        }
        break;
    case EditorUiObjectIcon::Camera:
        draw->AddRect({ center.x - radius, center.y - 3.8f * scale },
            { center.x + 2.f * scale, center.y + 3.8f * scale }, color,
            1.5f * scale, 0, line);
        draw->AddTriangle({ center.x + 2.f * scale, center.y - 2.5f * scale },
            { center.x + radius, center.y - 4.5f * scale },
            { center.x + radius, center.y + 4.5f * scale }, color, line);
        break;
    case EditorUiObjectIcon::Audio:
        draw->AddTriangleFilled({ center.x - radius, center.y - 2.f * scale },
            { center.x - 2.f * scale, center.y - 2.f * scale },
            { center.x + 1.f * scale, center.y - radius }, color);
        draw->AddTriangleFilled({ center.x - radius, center.y + 2.f * scale },
            { center.x - 2.f * scale, center.y + 2.f * scale },
            { center.x + 1.f * scale, center.y + radius }, color);
        draw->AddArc(center, 3.5f * scale, -.75f, .75f, color, line);
        draw->AddArc(center, 6.f * scale, -.75f, .75f, color, line);
        break;
    case EditorUiObjectIcon::Object:
    case EditorUiObjectIcon::Mesh:
    {
        const GuiVec2 back{ center.x, center.y - 5.f * scale };
        const GuiVec2 leftTop{ center.x - 5.f * scale,
            center.y - 2.f * scale };
        const GuiVec2 frontTop{ center.x, center.y + 1.f * scale };
        const GuiVec2 rightTop{ center.x + 5.f * scale,
            center.y - 2.f * scale };
        const GuiVec2 leftBottom{ leftTop.x, leftTop.y + 5.f * scale };
        const GuiVec2 frontBottom{ frontTop.x,
            frontTop.y + 5.f * scale };
        const GuiVec2 rightBottom{ rightTop.x,
            rightTop.y + 5.f * scale };
        const GuiU32 rgb = color & 0x00FFFFFFu;
        const unsigned alpha = color >> 24;
        draw->AddQuadFilled(back, leftTop, frontTop, rightTop,
            rgb | ((alpha * 3u / 10u) << 24));
        draw->AddQuadFilled(leftTop, frontTop, frontBottom, leftBottom,
            rgb | ((alpha * 2u / 10u) << 24));
        draw->AddQuadFilled(frontTop, rightTop, rightBottom, frontBottom,
            rgb | ((alpha / 10u) << 24));
        draw->AddLine(back, leftTop, color, line);
        draw->AddLine(back, rightTop, color, line);
        draw->AddLine(leftTop, frontTop, color, line);
        draw->AddLine(frontTop, rightTop, color, line);
        draw->AddLine(leftTop, leftBottom, color, line);
        draw->AddLine(frontTop, frontBottom, color, line);
        draw->AddLine(rightTop, rightBottom, color, line);
        draw->AddLine(leftBottom, frontBottom, color, line);
        draw->AddLine(frontBottom, rightBottom, color, line);
        break;
    }
    case EditorUiObjectIcon::Sprite:
        draw->AddRect({ center.x - radius, center.y - radius * .8f },
            { center.x + radius, center.y + radius * .8f }, color, 1.f, 0, line);
        draw->AddCircleFilled({ center.x + 2.8f * scale, center.y - 2.2f * scale },
            1.2f * scale, color);
        draw->AddTriangle({ center.x - 4.5f * scale, center.y + 3.5f * scale },
            { center.x - 1.f * scale, center.y },
            { center.x + 4.5f * scale, center.y + 3.5f * scale }, color, line);
        break;
    case EditorUiObjectIcon::Physics:
        draw->AddCircle(center, radius, color, 14, line);
        draw->AddCircleFilled(center, 1.6f * scale, color);
        draw->AddLine({ center.x - radius, center.y },
            { center.x + radius, center.y }, color, line);
        break;
    case EditorUiObjectIcon::UserInterface:
        draw->AddRect({ center.x - radius, center.y - radius * .8f },
            { center.x + radius, center.y + radius * .8f }, color, 1.f, 0, line);
        draw->AddLine({ center.x - radius, center.y - 2.f * scale },
            { center.x + radius, center.y - 2.f * scale }, color, line);
        draw->AddCircleFilled({ center.x - 3.5f * scale, center.y - 4.f * scale },
            .7f * scale, color);
        break;
    case EditorUiObjectIcon::Transform:
        draw->AddLine({ center.x - radius, center.y },
            { center.x + radius, center.y }, color, line);
        draw->AddLine({ center.x, center.y - radius },
            { center.x, center.y + radius }, color, line);
        draw->AddTriangleFilled({ center.x + radius, center.y },
            { center.x + 2.5f * scale, center.y - 2.f * scale },
            { center.x + 2.5f * scale, center.y + 2.f * scale }, color);
        draw->AddTriangleFilled({ center.x, center.y - radius },
            { center.x - 2.f * scale, center.y - 2.5f * scale },
            { center.x + 2.f * scale, center.y - 2.5f * scale }, color);
        break;
    default:
        draw->AddRectFilled({ center.x - 4.2f * scale, center.y - 4.2f * scale },
            { center.x + 4.2f * scale, center.y + 4.2f * scale }, color,
            1.4f * scale);
        break;
    }
}

template<typename DrawControl>
bool InspectorField(const char* label, DrawControl&& drawControl)
{
    const char* windowName = Gui::GetWindowTitle();
    const bool inspector = std::strncmp(windowName, "Properties", 10) == 0 &&
        (windowName[10] == '\0' || windowName[10] == ' ');
    if (!inspector || !label || label[0] == '#')
        return drawControl(label);

    const float rowStart = Gui::GetCursorPosX();
    const float rowWidth = Gui::GetWindowContentRegionMax().x - rowStart;
    const float labelWidth = Gui::CalcTextSize(label).x;
    if (rowWidth < 190.f || labelWidth > rowWidth * .40f)
        return drawControl(label);

    Gui::AlignTextToFramePadding();
    Gui::TextUnformatted(label);
    Gui::SameLine(0.f, 0.f);
    Gui::SetCursorPosX(rowStart + rowWidth * .44f);
    Gui::PushID(label);
    Gui::SetNextItemWidth(-FLT_MIN);
    const bool changed = drawControl("##value");
    Gui::PopID();
    return changed;
}
}

void GuiEditorUi::SetNextWindowRect(float x,float y,float w,float h){ Gui::SetNextWindowPos({x,y},GuiCond_FirstUseEver); Gui::SetNextWindowSize({w,h},GuiCond_FirstUseEver); }
bool GuiEditorUi::BeginModal(const char* title, bool open)
{
    if (open) Gui::OpenPopup(title);
    Gui::SetNextWindowSize(Gui::Px(GuiVec2{ 680.f, 420.f }), GuiCond_FirstUseEver);
    return Gui::BeginPopupModal(title, nullptr, GuiWindowFlags_AlwaysAutoResize);
}
void GuiEditorUi::EndModal() { Gui::EndPopup(); }
void GuiEditorUi::CloseModal() { Gui::CloseCurrentPopup(); }
bool GuiEditorUi::BeginViewportWindow(const char* title, bool* open)
{
    Gui::SetNextWindowScroll({0.f, 0.f});
    return BeginWindowWithFlags(title, open, true,
        GuiWindowFlags_NoScrollbar | GuiWindowFlags_NoScrollWithMouse);
}
bool GuiEditorUi::BeginWindow(const char* title, bool* open, bool noPadding)
{
    return BeginWindowWithFlags(title, open, noPadding, 0);
}
bool GuiEditorUi::BeginWindowWithFlags(const char* title, bool* open,
    bool noPadding, int flags)
{
    if (!Gui::HasNextWindowSize())
    {
        GuiWindowInfo window;
        const bool known = Gui::FindWindow(title, window);
        if (!window.docked && (!known || window.size.x < 64.f || window.size.y < 64.f))
        {
            const GuiVec2 workSize = Gui::GetMainViewport()->WorkSize;
            if (workSize.x > 0.f && workSize.y > 0.f)
                Gui::SetNextWindowSize({ workSize.x * 0.9f, workSize.y * 0.9f },
                    GuiCond_Always);
        }
    }
    if (noPadding)
        Gui::PushStyleVar(GuiStyleVar_WindowPadding, { 0.f, 0.f });
    const bool visible = Gui::Begin(title, open, flags);
    if (noPadding)
        Gui::PopStyleVar();
    return visible;
}
bool GuiEditorUi::CurrentWindowScreenRect(float& left, float& top,
    float& right, float& bottom) const
{
    const GuiVec2 position = Gui::GetWindowPos();
    const GuiVec2 size = Gui::GetWindowSize();
    left = position.x;
    top = position.y;
    right = position.x + size.x;
    bottom = position.y + size.y;
    return size.x > 0.f && size.y > 0.f;
}
bool GuiEditorUi::BeginViewportOverlay(const char* id, float width, float height)
{
    const float availableWidth = std::max(0.f,
        m_viewportScreenMax.x - m_viewportScreenMin.x - ViewportTabWidth() - Gui::Px(16.f));
    const float panelTop = ViewportToolsTop(m_viewportScreenMin, m_viewportScreenMax);
    const float availableHeight = std::max(0.f,
        m_viewportScreenMax.y - panelTop - 8.f);
    const float panelWidth = std::min(Gui::Px(width), availableWidth);
    const float panelMaxHeight = std::min(Gui::Px(height), availableHeight);
    Gui::SetNextWindowPos({m_viewportScreenMax.x - panelWidth, panelTop},
        GuiCond_Always);
    Gui::SetNextWindowSizeConstraints({panelWidth, 0.f},
        {panelWidth, panelMaxHeight});
    Gui::SetNextWindowBgAlpha(0.94f);
    return Gui::Begin(id, nullptr, GuiWindowFlags_NoTitleBar |
        GuiWindowFlags_NoMove | GuiWindowFlags_NoResize |
        GuiWindowFlags_NoSavedSettings | GuiWindowFlags_NoDocking |
        GuiWindowFlags_AlwaysAutoResize);
}
int GuiEditorUi::ViewportSideTabs(const char*, const char* const* labels,
    int count, int active, float panelWidth)
{
    int selected = active;
    const float panelTop = ViewportToolsTop(m_viewportScreenMin, m_viewportScreenMax);
    const float availableHeight = std::max(0.f, m_viewportScreenMax.y - panelTop - 8.f);
    const float availableWidth = std::max(0.f,
        m_viewportScreenMax.x - m_viewportScreenMin.x - ViewportTabWidth() - Gui::Px(16.f));
    const float actualPanelWidth = std::min(Gui::Px(panelWidth), availableWidth);
    if (count <= 0 || availableHeight <= 0.f ||
        m_viewportScreenMax.x - m_viewportScreenMin.x < ViewportTabWidth())
        return selected;

    const GuiVec2 mouse = Gui::GetIO().MousePos;
    const bool windowHovered = Gui::IsWindowHovered();
    const float hitX = m_viewportScreenMax.x - ViewportTabWidth() -
        (active >= 0 ? actualPanelWidth : 0.f);
    float hitY = panelTop;
    for (int i = 0; i < count; ++i)
    {
        const char* label = labels && labels[i] ? labels[i] : "?";
        const float remainingHeight = m_viewportScreenMax.y - hitY - 8.f;
        if (remainingHeight <= 0.f)
            break;
        const float tabHeight = std::min(remainingHeight,
            std::max(Gui::Px(82.f), Gui::CalcTextSize(label).x + Gui::Px(24.f)));
        if (windowHovered && mouse.x >= hitX &&
            mouse.x < hitX + ViewportTabWidth() && mouse.y >= hitY &&
            mouse.y < hitY + tabHeight &&
            Gui::IsMouseClicked(GuiMouseButton_Left))
            selected = active == i ? -1 : i;
        hitY += tabHeight + Gui::GetStyle().ItemSpacing.y;
    }

    const float tabX = m_viewportScreenMax.x - ViewportTabWidth() -
        (selected >= 0 ? actualPanelWidth : 0.f);
    float tabY = panelTop;
    for (int i = 0; i < count; ++i)
    {
        const char* label = labels && labels[i] ? labels[i] : "?";
        const float remainingHeight = m_viewportScreenMax.y - tabY - 8.f;
        if (remainingHeight <= 0.f)
            break;
        const GuiVec2 tabSize{ViewportTabWidth(), std::min(remainingHeight,
            std::max(Gui::Px(82.f), Gui::CalcTextSize(label).x + Gui::Px(24.f)))};
        const GuiVec2 tabMin{tabX, tabY};
        const GuiVec2 tabMax{tabX + tabSize.x, tabY + tabSize.y};
        Gui::NameRegion(label, tabMin, tabMax);
        GuiDrawList* draw = Gui::GetWindowDrawList();
        const GuiU32 background = Gui::GetColorU32(selected == i
            ? GuiCol_TabSelected : GuiCol_Tab);
        draw->AddRectFilled(tabMin, tabMax, background, 5.f,
            GuiDrawFlags_RoundCornersLeft);
        draw->AddLine({tabMin.x + 1.f, tabMin.y + 7.f},
            {tabMin.x + 1.f, tabMax.y - 7.f},
            Gui::GetColorU32(selected == i ? GuiCol_CheckMark
                : GuiCol_Border), 2.f);
        draw->AddTextUpwards({(tabMin.x + tabMax.x) * 0.5f, (tabMin.y + tabMax.y) * 0.5f},
            Gui::GetColorU32(selected == i ? GuiCol_CheckMark : GuiCol_Text), label);
        tabY += tabSize.y + Gui::GetStyle().ItemSpacing.y;
    }
    return selected;
}
bool GuiEditorUi::BeginViewportHeader(const char* id, float width)
{
    const float viewportWidth = std::max(0.f,
        m_viewportScreenMax.x - m_viewportScreenMin.x);
    // Keep the mode selector in the top left; the view cube owns the right.
    const float availableWidth = viewportWidth - Gui::Px(8.f + 70.f);
    if (availableWidth < Gui::Px(120.f))
        return false;

    const float headerWidth = std::min(Gui::Px(width), availableWidth);
    Gui::SetNextWindowPos({m_viewportScreenMin.x + Gui::Px(8.f),
        m_viewportScreenMin.y + Gui::Px(6.f)},
        GuiCond_Always);
    Gui::SetNextWindowSizeConstraints({headerWidth, 0.f},
        {headerWidth, Gui::Px(48.f)});
    Gui::SetNextWindowBgAlpha(0.92f);
    Gui::PushStyleVar(GuiStyleVar_WindowPadding, Gui::Px(GuiVec2{8.f, 6.f}));
    const bool visible = Gui::Begin(id, nullptr,
        GuiWindowFlags_NoTitleBar | GuiWindowFlags_NoMove |
        GuiWindowFlags_NoResize | GuiWindowFlags_NoSavedSettings |
        GuiWindowFlags_NoDocking | GuiWindowFlags_NoScrollbar |
        GuiWindowFlags_NoScrollWithMouse |
        GuiWindowFlags_AlwaysAutoResize);
    Gui::PopStyleVar();
    if (!visible)
        Gui::End();
    return visible;
}
bool GuiEditorUi::EndViewportHeader()
{
    const bool clicked = Gui::IsWindowHovered() &&
        Gui::IsMouseClicked(GuiMouseButton_Left);
    Gui::End();
    return clicked;
}
bool GuiEditorUi::BeginViewportHeaderDropdown(const char* id,
    const char* preview, float width, float maxHeight)
{
    const float popupWidth = std::min(Gui::Px(300.f), std::max(Gui::Px(120.f),
        m_viewportScreenMax.x - m_viewportScreenMin.x - Gui::Px(16.f)));
    const float popupHeight = std::min(Gui::Px(maxHeight), std::max(Gui::Px(100.f),
        m_viewportScreenMax.y - Gui::GetCursorScreenPos().y - 40.f));
    Gui::SetNextItemWidth(width);
    Gui::SetNextWindowSizeConstraints({popupWidth, 0.f},
        {popupWidth, popupHeight});
    return Gui::BeginCombo(id, preview, GuiComboFlags_HeightLargest);
}
void GuiEditorUi::EndViewportHeaderDropdown(){Gui::EndCombo();}
void GuiEditorUi::EndWindow(){Gui::End();}
bool GuiEditorUi::IsWindowFocused() const{return Gui::IsWindowFocused(GuiFocusedFlags_RootAndChildWindows);}
void GuiEditorUi::WindowTitleTooltip(const char* text)
{
    if (text && Gui::IsWindowHovered())
        Gui::SetTooltip("%s", text);
}
void GuiEditorUi::PushId(const void* id){Gui::PushID(id);}
void GuiEditorUi::PushId(const char* id){Gui::PushID(id);}
void GuiEditorUi::PopId(){Gui::PopID();}
bool GuiEditorUi::Button(const char* label,float width,float height)
{
    const bool pressed=Gui::Button(label,{width,height});
    const float hover=AnimateInteraction(Gui::GetItemID(),Gui::IsItemHovered());
    if(hover>.01f){
        GuiVec4 accent=Gui::GetStyleColorVec4(GuiCol_CheckMark);
        accent.w*=hover*.8f;
        Gui::GetWindowDrawList()->AddRect(Gui::GetItemRectMin(),
            Gui::GetItemRectMax(),Gui::GetColorU32(accent),
            Gui::GetStyle().FrameRounding,0,1.f+hover);
    }
    return pressed;
}
EditorUiBreadcrumbResult GuiEditorUi::Breadcrumb(const char* label,
    const char* const* childFolders, int childFolderCount)
{
    (void)childFolders;
    (void)childFolderCount;
    EditorUiBreadcrumbResult result;
    const GuiVec2 position = Gui::GetCursorScreenPos();
    const GuiVec2 size = Gui::CalcTextSize(label);
    Gui::InvisibleButton("##breadcrumb", size);
    Gui::NameItem(label);
    const bool hovered = Gui::IsItemHovered();
    result.clicked = Gui::IsItemClicked(GuiMouseButton_Left);
    const GuiU32 color = Gui::GetColorU32(hovered
        ? GuiCol_Text : GuiCol_TextDisabled);
    GuiDrawList* drawList = Gui::GetWindowDrawList();
    drawList->AddText(position, color, label);
    drawList->AddLine({ position.x, position.y + size.y + 1.f },
        { position.x + size.x, position.y + size.y + 1.f }, color, 1.f);
    return result;
}
void GuiEditorUi::Label(const char* t){Gui::TextUnformatted(t);}
void GuiEditorUi::DisabledLabel(const char* t){Gui::TextDisabled("%s",t);}
void GuiEditorUi::ColoredLabel(const char* t,EditorUiColor c){Gui::TextColored({c.r,c.g,c.b,c.a},"%s",t);}
void GuiEditorUi::BeginTextWrap(){Gui::PushTextWrapPos(0.f);}
void GuiEditorUi::EndTextWrap(){Gui::PopTextWrapPos();}
void GuiEditorUi::SameLine(){Gui::SameLine();}
void GuiEditorUi::SameLineRight(float width)
{
    const float right = Gui::GetWindowContentRegionMax().x;
    const float previousRight = Gui::GetItemRectMax().x -
        Gui::GetWindowPos().x + Gui::GetStyle().ItemSpacing.x;
    Gui::SameLine(std::max(previousRight, right - width));
}
void GuiEditorUi::Separator(){Gui::Separator();} void GuiEditorUi::Spacing(){Gui::Spacing();}
void GuiEditorUi::Indent(float width){Gui::Indent(Gui::Px(width));}
void GuiEditorUi::Unindent(float width){Gui::Unindent(Gui::Px(width));}
void GuiEditorUi::SetNextItemMixedValue(bool mixed){m_nextItemMixed=mixed;}
bool GuiEditorUi::ConsumeMixedValue(){const bool mixed=m_nextItemMixed;m_nextItemMixed=false;return mixed;}
bool GuiEditorUi::Checkbox(const char*l,bool*v){const bool mixed=ConsumeMixedValue();if(mixed)Gui::PushMixedValue();const bool changed=InspectorField(l,[&](const char* id){return Gui::Checkbox(id,v);});if(mixed)Gui::PopMixedValue();return changed;}
bool GuiEditorUi::InputText(const char*l,char*b,size_t s){const bool mixed=ConsumeMixedValue();if(l&&l[0]=='#'&&l[1]=='#')Gui::SetNextItemWidth(-FLT_MIN);if(!mixed)return InspectorField(l,[&](const char* id){return Gui::InputText(id,b,s);});std::vector<char> display(s,0);strncpy_s(display.data(),s,"-",_TRUNCATE);const bool changed=InspectorField(l,[&](const char* id){return Gui::InputText(id,display.data(),s);});if(changed)strncpy_s(b,s,display.data(),_TRUNCATE);return changed;}
bool GuiEditorUi::SearchInput(const char* label,char* buffer,size_t size,
    const char* hint)
{
    Gui::SetNextItemWidth(-FLT_MIN);
    return Gui::InputTextWithHint(label,hint,buffer,size);
}
bool GuiEditorUi::InputTextSubmit(const char*l,char*b,size_t s){if(l&&l[0]=='#'&&l[1]=='#')Gui::SetNextItemWidth(-FLT_MIN);return InspectorField(l,[&](const char* id){return Gui::InputText(id,b,s,GuiInputTextFlags_EnterReturnsTrue);});}
void GuiEditorUi::ReadOnlyTextBlock(const char* label,const char* text,bool scrollToBottom,float reservedBottom)
{
    const char* value=text?text:"";
    GuiVec2 available=Gui::GetContentRegionAvail();
    available.y=std::max(1.f,available.y-reservedBottom);
    Gui::TextBlock(label,value,available,scrollToBottom);
}
bool GuiEditorUi::DragFloat(const char*l,float*v,float s,float a,float b){const bool mixed=ConsumeMixedValue();return InspectorField(l,[&](const char* id){return Gui::DragFloat(id,v,s,a,b,mixed?"-":"%.3f");});}
bool GuiEditorUi::DragFloat3(const char*l,float*v,float s,float a,float b){const bool mixed=ConsumeMixedValue();return InspectorField(l,[&](const char* id){return Gui::DragFloat3(id,v,s,a,b,mixed?"-":"%.3f");});}
bool GuiEditorUi::IsAnyItemActive() const{return Gui::IsAnyItemActive();}
bool GuiEditorUi::ColorEdit3(const char*l,float*v){const bool mixed=ConsumeMixedValue();return InspectorField(l,[&](const char* id){return mixed?Gui::DragFloat3(id,v,.01f,0.f,1.f,"-"):Gui::ColorEdit3(id,v);});}
bool GuiEditorUi::ColorEdit4(const char*l,float*v){const bool mixed=ConsumeMixedValue();return InspectorField(l,[&](const char* id){return mixed?Gui::DragFloat4(id,v,.01f,0.f,1.f,"-"):Gui::ColorEdit4(id,v);});}
bool GuiEditorUi::SliderInt(const char*l,int*v,int a,int b){return InspectorField(l,[&](const char* id){return Gui::SliderInt(id,v,a,b);});}
bool GuiEditorUi::SliderFloat(const char*l,float*v,float a,float b){return InspectorField(l,[&](const char* id){return Gui::SliderFloat(id,v,a,b,"%.0f units");});}

void GuiEditorUi::BandStrip(const char* label, const Band* bands, size_t count, const Mark* marks,
    size_t markCount)
{
    float total = 0.f;
    for (size_t i = 0; i < count; ++i) total += std::max(bands[i].width, 0.f);
    if (count == 0 || total <= 0.f) return;
    Gui::PushID(label);
    const char* visibleEnd = std::strstr(label, "##");
    Gui::TextUnformatted(label, visibleEnd);
    const float textHeight = Gui::GetTextLineHeight();
    const float width = std::max(1.f, Gui::GetContentRegionAvail().x);
    const float inset = std::min(8.f, width * .1f);
    const float stripWidth = std::max(1.f, width - inset * 2.f);
    const GuiVec2 origin = Gui::GetCursorScreenPos();
    const float top = origin.y + 2.f, bottom = top + textHeight * 2.f + 4.f;
    Gui::InvisibleButton("##strip", GuiVec2(width, bottom - origin.y + 4.f));
    const bool hovered = Gui::IsItemHovered();
    const auto x = [&](float at) { return origin.x + inset + stripWidth * std::clamp(at / total, 0.f, 1.f); };
    const auto colour = [](const Engine::Core::InspectorColor& c) {
        return GUI_COL32(int(std::clamp(c.r, 0.f, 1.f) * 255.f), int(std::clamp(c.g, 0.f, 1.f) * 255.f),
            int(std::clamp(c.b, 0.f, 1.f) * 255.f), int(std::clamp(c.a, 0.f, 1.f) * 255.f));
    };
    auto* draw = Gui::GetWindowDrawList();
    float at = 0.f;
    int hoveredBand = -1;
    for (size_t i = 0; i < count; ++i)
    {
        const float left = x(at), right = x(at + std::max(bands[i].width, 0.f));
        at += std::max(bands[i].width, 0.f);
        draw->AddRectFilled(GuiVec2(left, top), GuiVec2(right, bottom), colour(bands[i].color));
        draw->AddLine(GuiVec2(left, top), GuiVec2(left, bottom), GUI_COL32(20, 20, 20, 255));
        const GuiVec2 size = Gui::CalcTextSize(bands[i].label);
        draw->PushClipRect(GuiVec2(left, top), GuiVec2(right, bottom), true);
        draw->AddText(GuiVec2((left + right - size.x) * .5f, (top + bottom - size.y) * .5f), GUI_COL32_WHITE,
            bands[i].label);
        draw->PopClipRect();
        const float mouse = Gui::GetIO().MousePos.x;
        if (hovered && mouse >= left && mouse < right) hoveredBand = int(i);
    }
    draw->AddRect(GuiVec2(x(0.f), top), GuiVec2(x(total), bottom), GUI_COL32(20, 20, 20, 255));
    for (size_t i = 0; i < markCount; ++i)
    {
        const GuiU32 c = colour(marks[i].color);
        for (const float offset : marks[i].doubled ? std::initializer_list<float>{-1.5f, 1.5f}
                                                   : std::initializer_list<float>{0.f})
        {
            const float mx = x(marks[i].position) + offset;
            if (!marks[i].dashed) { draw->AddLine(GuiVec2(mx, top), GuiVec2(mx, bottom), c, 2.f); continue; }
            for (float y = top; y < bottom; y += 6.f)
                draw->AddLine(GuiVec2(mx, y), GuiVec2(mx, std::min(y + 3.f, bottom)), c, 2.f);
        }
    }
    if (hoveredBand >= 0 && bands[hoveredBand].tooltip && *bands[hoveredBand].tooltip)
        Gui::SetTooltip("%s", bands[hoveredBand].tooltip);
    Gui::PopID();
}

bool GuiEditorUi::LodRangeSlider(const char* label, float* boundaries,
    int boundaryCount, float maximum, const char* const* segmentLabels)
{
    if (boundaryCount < 0 || maximum <= 0.f) return false;
    Gui::PushID(label);
    const char* visibleEnd = std::strstr(label, "##");
    Gui::TextUnformatted(label, visibleEnd);
    const float textHeight = Gui::GetTextLineHeight();
    const float width = std::max(1.f, Gui::GetContentRegionAvail().x);
    const float inset = std::min(8.f, width * .1f);
    const float trackWidth = std::max(1.f, width - inset * 2.f);
    const GuiVec2 origin = Gui::GetCursorScreenPos();
    const float top = origin.y + textHeight + 5.f;
    const float bottom = top + textHeight + 12.f;
    Gui::InvisibleButton("##range", GuiVec2(width, textHeight * 3.f + 24.f));
    const bool hovered = Gui::IsItemHovered();
    const bool active = Gui::IsItemActive();
    const auto position = [&](float distance) {
        return origin.x + inset + trackWidth * std::clamp(distance / maximum, 0.f, 1.f);
    };
    const GuiID selectionId = Gui::GetID("selected boundary");
    if (boundaryCount > 0 && Gui::IsItemActivated())
    {
        int nearest = 0;
        for (int i = 1; i < boundaryCount; ++i)
            if (std::abs(Gui::GetIO().MousePos.x - position(boundaries[i])) <
                std::abs(Gui::GetIO().MousePos.x - position(boundaries[nearest]))) nearest = i;
        Gui::SetStateInt(selectionId, nearest);
    }
    bool changed = false;
    if (boundaryCount > 0 && active && Gui::IsMouseDown(GuiMouseButton_Left))
    {
        const int selected = std::clamp(Gui::GetStateInt(selectionId), 0, boundaryCount - 1);
        const float distance = (Gui::GetIO().MousePos.x - origin.x - inset) / trackWidth * maximum;
        const float value = std::clamp(distance,
            selected ? boundaries[selected - 1] : 0.f,
            selected + 1 < boundaryCount ? boundaries[selected + 1] : maximum);
        changed = boundaries[selected] != value;
        boundaries[selected] = value;
    }
    auto* draw = Gui::GetWindowDrawList();
    const GuiU32 colors[] = {GUI_COL32(65, 143, 100, 255),
        GUI_COL32(65, 119, 174, 255), GUI_COL32(143, 105, 165, 255), GUI_COL32(168, 128, 64, 255)};
    for (int i = 0; i <= boundaryCount; ++i)
    {
        const float left = position(i ? boundaries[i - 1] : 0.f);
        const float right = position(i < boundaryCount ? boundaries[i] : maximum);
        draw->AddRectFilled(GuiVec2(left, top), GuiVec2(right, bottom), colors[i % 4]);
        const GuiVec2 size = Gui::CalcTextSize(segmentLabels[i]);
        draw->PushClipRect(GuiVec2(left, top), GuiVec2(right, bottom), true);
        draw->AddText(GuiVec2((left + right - size.x) * .5f, top + 6.f),
            GUI_COL32_WHITE, segmentLabels[i]);
        draw->PopClipRect();
    }
    for (int i = 0; i < boundaryCount; ++i)
    {
        const float x = position(boundaries[i]);
        draw->AddLine(GuiVec2(x, top - 3.f), GuiVec2(x, bottom + 3.f), GUI_COL32_WHITE, 2.f);
        draw->AddCircleFilled(GuiVec2(x, bottom + 3.f), 4.f, GUI_COL32_WHITE);
    }
    draw->AddText(GuiVec2(origin.x + inset, origin.y), Gui::GetColorU32(GuiCol_Text), "0 m");
    char endLabel[48];
    std::snprintf(endLabel, sizeof(endLabel), "%.1f m", maximum);
    draw->AddText(GuiVec2(origin.x + width - inset - Gui::CalcTextSize(endLabel).x, origin.y),
        Gui::GetColorU32(GuiCol_Text), endLabel);
    if (hovered || active)
    {
        Gui::BeginTooltip();
        Gui::TextUnformatted("Drag a boundary to change where the next LOD starts.");
        for (int i = 0; i < boundaryCount; ++i)
            Gui::Text("%s starts: %.2f m", segmentLabels[i + 1], boundaries[i]);
        Gui::EndTooltip();
    }
    // Numeric fields also support precise values and keyboard editing.
    if (boundaryCount > 0 && Gui::TreeNode("Exact LOD distances"))
    {
        for (int i = 0; i < boundaryCount; ++i)
        {
            Gui::PushID(i);
            const std::string field = std::string(segmentLabels[i + 1]) + " starts (m)";
            changed |= InspectorField(field.c_str(), [&](const char* id) {
                return Gui::DragFloat(id, &boundaries[i], .1f,
                    i ? boundaries[i - 1] : 0.f,
                    i + 1 < boundaryCount ? boundaries[i + 1] : maximum, "%.2f");
            });
            boundaries[i] = std::clamp(boundaries[i], i ? boundaries[i - 1] : 0.f,
                i + 1 < boundaryCount ? boundaries[i + 1] : maximum);
            Gui::PopID();
        }
        Gui::TreePop();
    }
    Gui::PopID();
    return changed;
}

bool GuiEditorUi::InputUInt(const char*l,uint32_t*v){return InspectorField(l,[&](const char* id){return Gui::InputUInt(id,v);});}
void GuiEditorUi::ValueLabel(const char*l,const char*v){const char* value=ConsumeMixedValue()?"-":v;InspectorField(l,[&](const char* id){Gui::LabelText(id,value);return false;});}
bool GuiEditorUi::CollapsingHeader(const char*l,bool d){return Gui::CollapsingHeader(l,d?GuiTreeNodeFlags_DefaultOpen:0);}
bool GuiEditorUi::PropertyGroupHeader(const char* label,bool defaultOpen)
{
    (void)defaultOpen;
    Gui::Spacing();
    Gui::TextDisabled("%s",label);
    return true;
}
bool GuiEditorUi::ComponentHeader(EditorUiObjectIcon icon,const char* label,
    bool defaultOpen)
{
    Gui::PushID(label);
    const GuiStyle& style=Gui::GetStyle();
    const GuiVec4 background=Gui::GetStyleColorVec4(GuiCol_WindowBg);
    const GuiVec4 header=Gui::GetStyleColorVec4(GuiCol_Header);
    const GuiVec4 accent=Gui::GetStyleColorVec4(GuiCol_CheckMark);
    Gui::PushStyleVar(GuiStyleVar_FramePadding,
        {style.FramePadding.x+2.f,style.FramePadding.y+1.f});
    Gui::PushStyleColor(GuiCol_Header,Gui::Lerp(background,header,.55f));
    Gui::PushStyleColor(GuiCol_HeaderHovered,
        Gui::Lerp(background,Gui::GetStyleColorVec4(GuiCol_HeaderHovered),.78f));
    Gui::PushStyleColor(GuiCol_HeaderActive,
        Gui::Lerp(background,Gui::GetStyleColorVec4(GuiCol_HeaderActive),.85f));
    const GuiTreeNodeFlags flags=defaultOpen?GuiTreeNodeFlags_DefaultOpen:0;
    const bool open=Gui::CollapsingHeader("##componentHeader",flags);
    Gui::NameItem(label);
    const GuiVec2 minimum=Gui::GetItemRectMin();
    const GuiVec2 maximum=Gui::GetItemRectMax();
    const float hover=AnimateInteraction(Gui::GetItemID(),Gui::IsItemHovered(),12.f);
    Gui::PopStyleColor(3);
    Gui::PopStyleVar();
    const float iconSize=Gui::Px(16.f);
    const float iconLeft=minimum.x+Gui::GetFontSize()+
        style.FramePadding.x;
    const GuiVec2 center{iconLeft+iconSize*.5f,(minimum.y+maximum.y)*.5f};
    const GuiVec4 iconColor=Gui::Lerp(Gui::GetStyleColorVec4(GuiCol_TextDisabled),
        accent,.55f+hover*.35f);
    GuiDrawList* draw=Gui::GetWindowDrawList();
    const float rounding=std::max(style.FrameRounding,4.f);
    draw->AddRect(minimum,maximum,
        Gui::GetColorU32(Gui::Lerp(Gui::GetStyleColorVec4(GuiCol_Border),
            accent,hover*.3f)),rounding,0,1.f);
    draw->AddRectFilled({minimum.x+1.f,minimum.y+1.f},
        {minimum.x+4.f,maximum.y-1.f},
        Gui::GetColorU32(Gui::Lerp(header,accent,.7f)),rounding,
        GuiDrawFlags_RoundCornersLeft);
    draw->AddRectFilled({iconLeft-Gui::Px(2.f),center.y-Gui::Px(9.f)},
        {iconLeft+iconSize+Gui::Px(2.f),center.y+Gui::Px(9.f)},
        Gui::GetColorU32(Gui::Lerp(background,accent,.16f)),3.f);
    DrawObjectIcon(draw,icon,center,Gui::Px(.92f+hover*.08f),
        Gui::GetColorU32(iconColor));
    const GuiVec2 textSize=Gui::CalcTextSize(label);
    draw->AddText({iconLeft+iconSize+Gui::Px(8.f),
        minimum.y+(maximum.y-minimum.y-textSize.y)*.5f},
        Gui::GetColorU32(GuiCol_Text),label);
    Gui::PopID();
    return open;
}
void GuiEditorUi::SetNextComponentHeaderOpen(bool open)
{
    Gui::SetNextItemOpen(open, GuiCond_Always);
}
void GuiEditorUi::ScrollItemIntoView()
{
    Gui::SetScrollHereY(.15f);
}
bool GuiEditorUi::TreeNode(const void*id,const char*l,bool s,bool leaf,bool d){GuiTreeNodeFlags f=GuiTreeNodeFlags_OpenOnArrow|GuiTreeNodeFlags_SpanAvailWidth|(s?GuiTreeNodeFlags_Selected:0)|(d?GuiTreeNodeFlags_DefaultOpen:0);if(leaf)f|=GuiTreeNodeFlags_Leaf|GuiTreeNodeFlags_NoTreePushOnOpen;return Gui::TreeNodeEx(id,f,l);}
void GuiEditorUi::TreePop(){Gui::TreePop();}
bool GuiEditorUi::SkipObjectTreeRowIfClipped(const void* id,bool leaf,bool expandForFilter,bool& open)
{
    open=false;
    const float height=Gui::GetFrameHeight();
    if(Gui::IsRectVisible(GuiVec2(std::max(Gui::GetContentRegionAvail().x,1.f),height))) return false;
    // Open as ObjectTreeRow would draw it (rows with children start open).
    if(!leaf){
        const auto found=m_objectTreeOpen.find(id);
        open=expandForFilter || found==m_objectTreeOpen.end() || found->second;
    }
    Gui::Dummy(GuiVec2(1.f,height));
    if(open){
        // As the drawn row: its ID and the tree's indent (ObjectTreePop pops).
        Gui::PushID(id);
        Gui::TreePush("##object");
        Gui::PopID();
    }
    return true;
}

EditorUiObjectRowResult GuiEditorUi::ObjectTreeRow(const void* id,
    EditorUiObjectIcon icon,char* name,size_t size,bool* enabled,bool selected,
    bool leaf,bool lockName,bool enabledInHierarchy,int hierarchyDepth,
    bool lastSibling,uint64_t ancestorGuideMask,bool expandForFilter,
    uint8_t* editorOverlays,uint8_t extraOverlayOptions)
{
    EditorUiObjectRowResult result;
    (void)size;
    Gui::PushID(id);
    const bool hasChildren=!leaf;
    auto [openState,inserted]=m_objectTreeOpen.emplace(id,hasChildren);
    (void)inserted;
    const bool hadChildren=m_objectHadChildren[id];
    if(hasChildren&&!hadChildren)
        openState->second=true;
    m_objectHadChildren[id]=hasChildren;
    if(hasChildren)
        Gui::SetNextItemOpen(expandForFilter || openState->second,GuiCond_Always);
    GuiTreeNodeFlags flags=GuiTreeNodeFlags_OpenOnArrow|
        GuiTreeNodeFlags_SpanAvailWidth|GuiTreeNodeFlags_FramePadding|
        GuiTreeNodeFlags_AllowOverlap|
        (selected?GuiTreeNodeFlags_Selected:0);
    if(leaf)flags|=GuiTreeNodeFlags_Leaf|GuiTreeNodeFlags_NoTreePushOnOpen;
    Gui::SetNextItemAllowOverlap();
    result.open=Gui::TreeNodeEx("##object",flags);
    if(hasChildren)Gui::NameItem(name);
    const bool rowHovered=Gui::IsItemHovered();
    const float hover=AnimateInteraction(Gui::GetItemID(),rowHovered,12.f);
    if(hasChildren && !expandForFilter)
        openState->second=result.open;
    const GuiVec2 rowMinimum=Gui::GetItemRectMin();
    const GuiVec2 rowMaximum=Gui::GetItemRectMax();
    const float hierarchyIndent=std::max(Gui::GetStyle().IndentSpacing,1.f);
    const float branchX=rowMinimum.x-hierarchyIndent*.5f;
    const float rowCenterY=(rowMinimum.y+rowMaximum.y)*.5f;
    GuiVec4 guideColor=Gui::GetStyleColorVec4(GuiCol_Separator);
    guideColor.w*=.7f;
    GuiDrawList* hierarchyDraw=Gui::GetWindowDrawList();
    if(hover>.01f){
        GuiVec4 hoverColor=Gui::GetStyleColorVec4(GuiCol_HeaderHovered);
        hoverColor.w*=hover*.32f;
        hierarchyDraw->AddRectFilled(rowMinimum,rowMaximum,
            Gui::GetColorU32(hoverColor),Gui::GetStyle().FrameRounding);
    }
    for(int level=0;level<hierarchyDepth;++level){
        if(level<64&&(ancestorGuideMask&(uint64_t{1}<<level))){
            const float x=branchX-static_cast<float>(hierarchyDepth-level)*hierarchyIndent;
            hierarchyDraw->AddLine({x,rowMinimum.y},{x,rowMaximum.y},
                Gui::GetColorU32(guideColor),1.f);
        }
    }
    hierarchyDraw->AddLine({branchX,rowMinimum.y},
        {branchX,lastSibling?rowCenterY:rowMaximum.y},
        Gui::GetColorU32(guideColor),1.f);
    hierarchyDraw->AddLine({branchX,rowCenterY},{rowMinimum.x+4.f,rowCenterY},
        Gui::GetColorU32(guideColor),1.f);
    result.clicked=Gui::IsItemClicked()&&!Gui::IsItemToggledOpen();
    result.doubleClicked=Gui::IsItemHovered()&&Gui::IsMouseDoubleClicked(GuiMouseButton_Left);
    const EditorUiHierarchyDropResult drop=HierarchyDropTarget("ENGINE_SCENE_OBJECT");
    result.dropHovered=drop.position!=EditorUiHierarchyDropPosition::None;
    result.dropPosition=drop.position;
    if(result.dropHovered){
        const float indent=std::max(Gui::GetStyle().IndentSpacing,1.f);
        const float rootX=rowMinimum.x-static_cast<float>(hierarchyDepth)*indent;
        const int maximumDepth=hierarchyDepth+
            (drop.position==EditorUiHierarchyDropPosition::AsChild?1:0);
        result.dropDepth=std::clamp(static_cast<int>(
            std::floor((Gui::GetIO().MousePos.x-rootX+indent*.35f)/indent)),
            0,maximumDepth);
        const bool makeChild=drop.position==EditorUiHierarchyDropPosition::AsChild&&
            result.dropDepth==hierarchyDepth+1;
        if(!makeChild){
            const float y=drop.position==EditorUiHierarchyDropPosition::Before
                ? rowMinimum.y:rowMaximum.y;
            const float x=rootX+static_cast<float>(result.dropDepth)*indent;
            GuiDrawList* preview=Gui::GetWindowDrawList();
            const GuiU32 color=GUI_COL32(90,160,255,255);
            preview->AddCircleFilled({x,y},3.f,color);
            preview->AddLine({x,y},{rowMaximum.x,y},color,3.f);
        }
    }
    if(drop.data&&drop.size==sizeof(const void*)){
        result.droppedItem=*static_cast<const void* const*>(drop.data);
    }
    // Picking a row up by its name and letting go of it there moves nothing.
    if(result.droppedItem==id)result.droppedItem=nullptr;
    const auto dragLastItem=[&]{
        if(!Gui::BeginDragDropSource(GuiDragDropFlags_SourceNoPreviewTooltip))return;
        result.dragActive=true;
        const void* payload=id;
        Gui::SetDragDropPayload("ENGINE_SCENE_OBJECT",&payload,sizeof(payload));
        Gui::EndDragDropSource();
    };
    dragLastItem();
    Gui::SameLine(0.f,2.f);
    if(enabled)
        result.enabledChanged=Gui::Checkbox("##enabled",enabled);
    else
        Gui::Dummy({Gui::GetFrameHeight(),Gui::GetFrameHeight()});
    result.clicked=result.clicked||Gui::IsItemClicked();
    Gui::SameLine(0.f,4.f);
    const float iconWidth=Gui::Px(18.f);
    const GuiVec2 iconMinimum=Gui::GetCursorScreenPos();
    Gui::Dummy({iconWidth,Gui::GetFrameHeight()});
    result.clicked=result.clicked||Gui::IsItemClicked();
    const GuiVec4 iconColor=Gui::Lerp(Gui::GetStyleColorVec4(GuiCol_TextDisabled),
        Gui::GetStyleColorVec4(GuiCol_CheckMark),hover);
    DrawObjectIcon(Gui::GetWindowDrawList(),icon,
        {iconMinimum.x+iconWidth*.5f,iconMinimum.y+Gui::GetFrameHeight()*.5f},
        Gui::Px(.92f+hover*.08f),Gui::GetColorU32(iconColor));
    Gui::SameLine(0.f,3.f);
    const char* display=name[0]?name:"(unnamed)";
    const GuiVec2 textMin=Gui::GetCursorScreenPos();
    const GuiVec2 textMax={
        Gui::GetWindowPos().x+Gui::GetWindowContentRegionMax().x,
        textMin.y+Gui::GetFrameHeight()};
    const GuiVec2 textSize=Gui::CalcTextSize(display);
    struct OverlayAction { uint8_t flag; const char* label; };
    const OverlayAction actions[]={
        {1,"Always show position arrows"},
        {2,"Always show rotation ellipses"},
        {4,"Always show scale handles"},
        {8,"Always show bones"},
        {16,"Always show skeleton joints"},
        {32,"Always show object bounds"},
        {64,"Always show light range or cone"},
        {128,"Always show camera frustum"}
    };
    int quickActions[3]{};
    int quickCount=0;
    bool hasMoreOptions=false;
    if(editorOverlays){
        if(selected){
            quickActions[0]=0;
            quickActions[1]=1;
            quickActions[2]=2;
            quickCount=3;
            hasMoreOptions=extraOverlayOptions!=0;
        }else{
            for(int index=0;index<8;++index){
                if(index>=3 && !(extraOverlayOptions&actions[index].flag)) continue;
                if(!(*editorOverlays&actions[index].flag)) continue;
                if(quickCount<3) quickActions[quickCount++]=index;
                else hasMoreOptions=true;
            }
        }
    }
    const float buttonWidth=Gui::GetFrameHeight();
    const float actionWidth=(quickCount+(hasMoreOptions?1:0))*buttonWidth;
    const float overlayActionsWidth=actionWidth>0.f?actionWidth+4.f:0.f;
    const float labelRight=std::max(textMin.x,
        rowMaximum.x-overlayActionsWidth-4.f);
    Gui::GetWindowDrawList()->PushClipRect(textMin,
        {labelRight,textMax.y},true);
    Gui::GetWindowDrawList()->AddText(
        {textMin.x,textMin.y+(textMax.y-textMin.y-textSize.y)*0.5f},
        Gui::GetColorU32(lockName?GuiCol_TextDisabled:GuiCol_Text),display);
    Gui::GetWindowDrawList()->PopClipRect();
    GuiVec4 separatorColor=Gui::GetStyleColorVec4(GuiCol_Separator);
    separatorColor.w*=0.45f;
    const GuiVec2 contentMin={branchX,textMax.y};
    const GuiVec2 contentMax={
        Gui::GetWindowPos().x+Gui::GetWindowContentRegionMax().x,textMax.y};
    Gui::GetWindowDrawList()->AddLine(
        contentMin,contentMax,Gui::GetColorU32(separatorColor),1.f);
    // Keep the name hit target on the same line as the arrow and checkbox.
    // A new-line dummy here used to add a second, empty row to every object.
    const float actionStart=std::max(textMin.x,rowMaximum.x-actionWidth-4.f);
    Gui::InvisibleButton("##name",
        {std::max(actionStart-textMin.x,1.f),Gui::GetFrameHeight()});
    Gui::NameItem(display);
    dragLastItem();     // lies over the row, so the row itself does not get the mouse here
    result.clicked=result.clicked||Gui::IsItemClicked();
    result.doubleClicked=result.doubleClicked||
        (Gui::IsItemHovered()&&Gui::IsMouseDoubleClicked(GuiMouseButton_Left));
    if(editorOverlays && (quickCount || hasMoreOptions)){
        Gui::SetCursorScreenPos({actionStart,textMin.y});
        for(int slot=0;slot<quickCount;++slot){
            const int index=quickActions[slot];
            if(slot) Gui::SameLine(0.f,0.f);
            const bool active=(*editorOverlays&actions[index].flag)!=0;
            Gui::PushID(index);
            if(active){
                Gui::PushStyleColor(GuiCol_Button,Gui::GetStyleColorVec4(GuiCol_HeaderActive));
                Gui::PushStyleColor(GuiCol_Text,Gui::GetStyleColorVec4(GuiCol_CheckMark));
            }
            if(Gui::Button("##overlay",{buttonWidth,buttonWidth})){
                *editorOverlays^=actions[index].flag;
                result.overlaysChanged=true;
            }
            const GuiVec2 minimum=Gui::GetItemRectMin();
            const GuiVec2 maximum=Gui::GetItemRectMax();
            const GuiVec2 center{(minimum.x+maximum.x)*.5f,
                (minimum.y+maximum.y)*.5f};
            GuiDrawList* icons=Gui::GetWindowDrawList();
            const GuiU32 ink=Gui::GetColorU32(active
                ? GuiCol_CheckMark:GuiCol_TextDisabled);
            if(index==0){
                icons->AddLine({center.x-5.f,center.y+5.f},
                    {center.x+5.f,center.y-5.f},ink,1.5f);
                icons->AddLine({center.x+5.f,center.y-5.f},
                    {center.x+1.f,center.y-5.f},ink,1.5f);
                icons->AddLine({center.x+5.f,center.y-5.f},
                    {center.x+5.f,center.y-1.f},ink,1.5f);
            }else if(index==1){
                icons->AddEllipse(center,{6.f,4.f},ink,1.5f);
                icons->AddCircleFilled({center.x+6.f,center.y},1.6f,ink);
            }else if(index==2){
                icons->AddLine({center.x-5.f,center.y+5.f},
                    {center.x+3.f,center.y-3.f},ink,1.5f);
                icons->AddRect({center.x+1.f,center.y-5.f},
                    {center.x+6.f,center.y},ink,0.f,0,1.5f);
            }else if(index==3){
                icons->AddLine({center.x-5.f,center.y+4.f},
                    {center.x+5.f,center.y-4.f},ink,2.f);
                icons->AddCircleFilled({center.x-5.f,center.y+4.f},2.f,ink);
                icons->AddCircleFilled({center.x+5.f,center.y-4.f},2.f,ink);
            }else if(index==4){
                icons->AddLine({center.x-5.f,center.y+4.f},
                    {center.x,center.y-4.f},ink,1.5f);
                icons->AddLine({center.x,center.y-4.f},
                    {center.x+5.f,center.y+4.f},ink,1.5f);
                icons->AddCircleFilled({center.x-5.f,center.y+4.f},2.f,ink);
                icons->AddCircleFilled({center.x,center.y-4.f},2.f,ink);
                icons->AddCircleFilled({center.x+5.f,center.y+4.f},2.f,ink);
            }else if(index==5){
                icons->AddRect({center.x-6.f,center.y-5.f},
                    {center.x+6.f,center.y+5.f},ink,0.f,0,1.5f);
            }else if(index==6){
                icons->AddCircle(center,5.f,ink,0,1.5f);
                icons->AddCircleFilled(center,1.5f,ink);
            }else{
                icons->AddRect({center.x-6.f,center.y-4.f},
                    {center.x+2.f,center.y+4.f},ink,0.f,0,1.5f);
                icons->AddLine({center.x+2.f,center.y-3.f},
                    {center.x+6.f,center.y-5.f},ink,1.5f);
                icons->AddLine({center.x+2.f,center.y+3.f},
                    {center.x+6.f,center.y+5.f},ink,1.5f);
            }
            if(Gui::IsItemHovered()) Gui::SetTooltip("%s",actions[index].label);
            if(active) Gui::PopStyleColor(2);
            Gui::PopID();
        }
        if(hasMoreOptions){
            if(quickCount) Gui::SameLine(0.f,0.f);
            if(Gui::Button("##more",{buttonWidth,buttonWidth}))
                Gui::OpenPopup("##overlayOptions");
            const GuiVec2 moreMin=Gui::GetItemRectMin();
            const GuiVec2 moreMax=Gui::GetItemRectMax();
            const GuiVec2 moreCenter{(moreMin.x+moreMax.x)*.5f,
                (moreMin.y+moreMax.y)*.5f};
            const GuiU32 moreInk=Gui::GetColorU32(GuiCol_Text);
            GuiDrawList* moreIcons=Gui::GetWindowDrawList();
            for(int dot=-1;dot<=1;++dot)
                moreIcons->AddCircleFilled(
                    {moreCenter.x,moreCenter.y+dot*4.f},1.5f,moreInk);
            if(Gui::IsItemHovered()) Gui::SetTooltip("More viewport overlays");
            if(Gui::BeginPopup("##overlayOptions")){
                for(int index=selected?3:0;index<8;++index){
                    if(index>=3 && !(extraOverlayOptions&actions[index].flag)) continue;
                    if(!selected){
                        if(!(*editorOverlays&actions[index].flag)) continue;
                        bool shown=false;
                        for(int slot=0;slot<quickCount;++slot)
                            shown|=quickActions[slot]==index;
                        if(shown) continue;
                    }
                    const bool active=(*editorOverlays&actions[index].flag)!=0;
                    if(Gui::MenuItem(actions[index].label,nullptr,active)){
                        *editorOverlays^=actions[index].flag;
                        result.overlaysChanged=true;
                    }
                }
                Gui::EndPopup();
            }
        }
    }
    if(!enabledInHierarchy&&!result.dragActive){
        // Effective hierarchy disablement is visual only. The checkbox still
        // reflects and edits this object's own saved enabled state.
        GuiVec4 dimColor=Gui::GetStyleColorVec4(GuiCol_WindowBg);
        dimColor.w=.58f;
        Gui::GetWindowDrawList()->AddRectFilled(
            rowMinimum,rowMaximum,Gui::GetColorU32(dimColor));
        Gui::GetWindowDrawList()->AddText(
            {textMin.x,textMin.y+(textMax.y-textMin.y-textSize.y)*.5f},
            Gui::GetColorU32(GuiCol_TextDisabled),display);
    }
    if(result.dragActive){
        // Remove the copy-like duplicate at the source and leave a subdued
        // placeholder showing where the lifted row came from.
        GuiDrawList* rowDraw=Gui::GetWindowDrawList();
        rowDraw->AddRectFilled(rowMinimum,rowMaximum,
            Gui::GetColorU32(GuiCol_WindowBg));
        rowDraw->AddRect(rowMinimum,rowMaximum,
            Gui::GetColorU32(GuiCol_Separator),2.f,0,1.f);

        // Draw one row-shaped moving item instead of the tooltip preview.
        const GuiVec2 mouse=Gui::GetIO().MousePos;
        const float ghostWidth=std::max(rowMaximum.x-rowMinimum.x,160.f);
        const GuiVec2 ghostMin={mouse.x+14.f,mouse.y+12.f};
        const GuiVec2 ghostMax={ghostMin.x+ghostWidth,ghostMin.y+Gui::GetFrameHeight()};
        GuiDrawList* foreground=Gui::GetForegroundDrawList();
        foreground->AddRectFilled(ghostMin,ghostMax,GUI_COL32(35,40,48,238),3.f);
        foreground->AddRect(ghostMin,ghostMax,GUI_COL32(90,160,255,255),3.f,0,1.5f);
        foreground->AddText({ghostMin.x+8.f,ghostMin.y+
            (ghostMax.y-ghostMin.y-textSize.y)*.5f},
            Gui::GetColorU32(GuiCol_Text),display);
    }
    if (!Gui::GetIO().KeyAlt &&
        Gui::IsMouseHoveringRect(rowMinimum, rowMaximum) &&
        Gui::IsMouseReleased(GuiMouseButton_Right))
    {
        const GuiIO& io = Gui::GetIO();
        const GuiVec2 clickPos = io.MouseClickedPos[GuiMouseButton_Right];
        const float dx = io.MousePos.x - clickPos.x;
        const float dy = io.MousePos.y - clickPos.y;
        const float dragDistanceSquared = std::max(
            io.MouseDragMaxDistanceSqr[GuiMouseButton_Right], dx * dx + dy * dy);
        result.contextMenuRequested =
            dragDistanceSquared < io.MouseDragThreshold * io.MouseDragThreshold;
    }
    Gui::PopID();
    return result;
}
void GuiEditorUi::ObjectTreePop(){Gui::TreePop();}
EditorUiHierarchyDropResult GuiEditorUi::HierarchyDropTarget(const char* type)
{
    EditorUiHierarchyDropResult result;
    const GuiVec2 minimum=Gui::GetItemRectMin(),maximum=Gui::GetItemRectMax();
    if(!Gui::BeginDragDropTarget())return result;
    const GuiPayload* payload=Gui::AcceptDragDropPayload(type,
        GuiDragDropFlags_AcceptBeforeDelivery|GuiDragDropFlags_AcceptNoDrawDefaultRect);
    if(payload){
        const float fraction=(Gui::GetIO().MousePos.y-minimum.y)/std::max(maximum.y-minimum.y,1.f);
        result.position=fraction<.25f?EditorUiHierarchyDropPosition::Before:
            (fraction>.75f?EditorUiHierarchyDropPosition::After:EditorUiHierarchyDropPosition::AsChild);
        GuiDrawList* draw=Gui::GetWindowDrawList();
        if(result.position==EditorUiHierarchyDropPosition::AsChild)
            draw->AddRect(minimum,maximum,Gui::GetColorU32(GuiCol_DragDropTarget),2.f,0,2.f);
        else{const float y=result.position==EditorUiHierarchyDropPosition::Before?minimum.y:maximum.y;
            draw->AddLine({minimum.x,y},{maximum.x,y},Gui::GetColorU32(GuiCol_DragDropTarget),2.f);}
        // The built-in delivery additionally requires this exact target ID
        // to have won acceptance on the previous frame. Hierarchy rows contain
        // overlapping tree/checkbox items, so that ID can change while the
        // pointer visibly remains over the same row. Once this typed payload
        // has reached the current hovered target, releasing the mouse is an
        // unambiguous drop and should be delivered.
        if(payload->IsDelivery()||!Gui::IsMouseDown(GuiMouseButton_Left)){
            const auto* bytes=static_cast<const unsigned char*>(payload->Data);
            m_dropResultPayload.assign(bytes,bytes+payload->DataSize);
            result.data=m_dropResultPayload.data();
            result.size=m_dropResultPayload.size();
        }
    }
    Gui::EndDragDropTarget();return result;
}
EditorUiHierarchyDropResult GuiEditorUi::HierarchyBackgroundDropTarget(const char* type)
{
    EditorUiHierarchyDropResult result;
    if(!Gui::BeginWindowDropTarget("##hierarchyBackgroundDrop"))return result;
    const GuiPayload* payload=Gui::AcceptDragDropPayload(type,
        GuiDragDropFlags_AcceptBeforeDelivery|GuiDragDropFlags_AcceptNoDrawDefaultRect);
    if(payload){
        result.position=EditorUiHierarchyDropPosition::AsChild;
        if(payload->IsDelivery()||!Gui::IsMouseDown(GuiMouseButton_Left)){
            const auto* bytes=static_cast<const unsigned char*>(payload->Data);
            m_dropResultPayload.assign(bytes,bytes+payload->DataSize);
            result.data=m_dropResultPayload.data();
            result.size=m_dropResultPayload.size();
        }
    }
    Gui::EndDragDropTarget();
    return result;
}
EditorUiObjectRowResult GuiEditorUi::ObjectHeader(const void* id,char* name,size_t size,bool* enabled,bool lockName)
{
    EditorUiObjectRowResult result;
    Gui::PushID(id);
    const float available=Gui::GetContentRegionAvail().x;
    Gui::SetNextItemWidth(available>125.f?available-110.f:available*0.62f);
    Gui::BeginDisabled(lockName);
    result.nameChanged=Gui::InputText("##name",name,size);
    Gui::EndDisabled();
    Gui::SameLine();
    result.enabledChanged=Gui::Checkbox("Enabled",enabled);
    Gui::PopID();
    return result;
}
bool GuiEditorUi::Selectable(const char*l,bool s,bool d){return Gui::Selectable(l,s,d?GuiSelectableFlags_AllowDoubleClick:0);}
EditorUiAssetTileResult GuiEditorUi::AssetTile(const char* label,
    const char* fallbackIcon, void* texture, bool selected, float size)
{
    EditorUiAssetTileResult result;
    size = std::max(size, 48.f);
    Gui::BeginGroup();
    if (selected)
    {
        Gui::PushStyleColor(GuiCol_Button,
            Gui::GetStyleColorVec4(GuiCol_HeaderActive));
        Gui::PushStyleColor(GuiCol_Border,
            Gui::GetStyleColorVec4(GuiCol_HeaderHovered));
        Gui::PushStyleVar(GuiStyleVar_FrameBorderSize, 2.f);
    }
    Gui::Button("##assetTile", { size, size });
    Gui::NameItem(label);
    if (Gui::IsItemVisible())
    {
        const float hover = AnimateInteraction(Gui::GetItemID(),
            Gui::IsItemHovered(), 12.f);
        const GuiVec2 minimum = Gui::GetItemRectMin();
        const GuiVec2 maximum = Gui::GetItemRectMax();
        GuiDrawList* drawList = Gui::GetWindowDrawList();
        const float padding = 6.f;
        if (texture)
        {
            drawList->AddImage(
                static_cast<GuiTextureID>(reinterpret_cast<uintptr_t>(texture)),
                { minimum.x + padding, minimum.y + padding },
                { maximum.x - padding, maximum.y - padding });
        }
        else if (fallbackIcon && *fallbackIcon)
        {
            const GuiVec2 nativeSize = Gui::CalcTextSize(fallbackIcon);
            const float fitWidth = nativeSize.x > 0.f
                ? Gui::GetFontSize() * (size - padding * 2.f) / nativeSize.x
                : Gui::GetFontSize();
            const float fontSize = std::min({ size * 0.42f, 48.f, fitWidth });
            const GuiVec2 iconSize = Gui::GetFont()->CalcTextSizeA(
                fontSize, FLT_MAX, 0.f, fallbackIcon);
            drawList->AddText(Gui::GetFont(), fontSize,
                { minimum.x + (size - iconSize.x) * 0.5f,
                  minimum.y + (size - iconSize.y) * 0.5f },
                Gui::GetColorU32(GuiCol_TextDisabled), fallbackIcon);
        }
        if (hover > .01f)
        {
            GuiVec4 accent = Gui::GetStyleColorVec4(GuiCol_CheckMark);
            accent.w *= hover * .85f;
            drawList->AddRect(minimum, maximum, Gui::GetColorU32(accent),
                Gui::GetStyle().FrameRounding, 0, 1.f + hover);
        }
    }
    if (selected)
    {
        Gui::PopStyleVar();
        Gui::PopStyleColor(2);
    }
    Gui::PushTextWrapPos(Gui::GetCursorPosX() + size);
    Gui::TextWrapped("%s", label);
    Gui::PopTextWrapPos();
    Gui::EndGroup();
    result.clicked = Gui::IsItemClicked(GuiMouseButton_Left);
    result.doubleClicked = Gui::IsItemHovered() &&
        Gui::IsMouseDoubleClicked(GuiMouseButton_Left);
    return result;
}
bool GuiEditorUi::IsRectVisible(float width,float height) const
{
    return Gui::IsRectVisible(GuiVec2(width,height));
}
float GuiEditorUi::AvailableContentWidth() const
{
    return Gui::GetContentRegionAvail().x;
}
EditorUiContextMenuResult GuiEditorUi::ContextMenu(const void* id,const char* addLabel,const char* deleteLabel,bool objectCreationMenu,const char* unpackLabel,bool clipboardActions,bool canPaste,bool propertiesAction,bool openRequested)
{
    EditorUiContextMenuResult result;
    const bool hasAdd=addLabel&&addLabel[0];
    const bool hasDelete=deleteLabel&&deleteLabel[0];
    const bool hasUnpack=unpackLabel&&unpackLabel[0];
    if(!hasAdd&&!hasDelete&&!hasUnpack&&!clipboardActions&&!propertiesAction)return result;
    Gui::PushID(id);
    if (openRequested)
        Gui::OpenPopup("##context");
    else if (!Gui::GetIO().KeyAlt && Gui::IsItemHovered() &&
        Gui::IsMouseReleased(GuiMouseButton_Right))
    {
        const GuiIO& io = Gui::GetIO();
        const GuiVec2 clickPos = io.MouseClickedPos[GuiMouseButton_Right];
        const float releaseDX = io.MousePos.x - clickPos.x;
        const float releaseDY = io.MousePos.y - clickPos.y;
        const float dragDistanceSquared = std::max(
            io.MouseDragMaxDistanceSqr[GuiMouseButton_Right],
            releaseDX * releaseDX + releaseDY * releaseDY);
        if (dragDistanceSquared < io.MouseDragThreshold * io.MouseDragThreshold)
            Gui::OpenPopup("##context");
    }
    if(Gui::BeginPopup("##context")){
        if(propertiesAction)
        {
            result.propertiesRequested = Gui::MenuItem("Properties");
            if (clipboardActions || hasAdd || hasDelete || hasUnpack)
                Gui::Separator();
        }
        if (clipboardActions)
        {
            result.copyRequested = Gui::MenuItem("Copy", nullptr, false,
                hasDelete);
            result.cutRequested = Gui::MenuItem("Cut", nullptr, false,
                hasDelete);
            result.pasteRequested = Gui::MenuItem("Paste", nullptr, false,
                canPaste);
            Gui::Separator();
        }
        if(hasAdd){
            if(objectCreationMenu){
                if(Gui::BeginMenu(addLabel)){
                    result.addRequested=Gui::MenuItem("Empty");
                    if(Gui::BeginMenu("3D")){
                        for(const PrimitiveObjectDefinition& primitive:PrimitiveObjectDefinitions())
                            if(Gui::MenuItem(primitive.name))result.primitive3D=primitive.name;
                        Gui::EndMenu();
                    }
                    if(Gui::BeginMenu("2D")){
                        result.addSpriteRequested=Gui::MenuItem("Sprite");
                        Gui::EndMenu();
                    }
                    result.addParticleEmitterRequested=Gui::MenuItem("Particle Emitter");
                    if(Gui::BeginMenu("Lighting")){
                        result.addLightProbeRequested=Gui::MenuItem("Light Probe");
                        result.addLightProbeGroupRequested=Gui::MenuItem("Light Probe Volume");
                        Gui::EndMenu();
                    }
                    // The project's entries (EditorExtensions.h); BeginMenu appends to an open submenu of the same name.
                    const auto& createItems=Engine::Editor::EditorExtensions::CreateItems();
                    for(size_t i=0;i<createItems.size();++i){
                        const auto& item=createItems[i];
                        if(!item.menu.empty()&&!Gui::BeginMenu(item.menu.c_str()))continue;
                        if(Gui::MenuItem(item.label.c_str()))result.createItem=int(i);
                        if(!item.tooltip.empty()&&Gui::IsItemHovered())Gui::SetTooltip("%s",item.tooltip.c_str());
                        if(!item.menu.empty())Gui::EndMenu();
                    }
                    Gui::EndMenu();
                }
            }else result.addRequested=Gui::MenuItem(addLabel);
        }
        if(hasUnpack)result.unpackRequested=Gui::MenuItem(unpackLabel);
        if(hasDelete)
        {
            result.combineRequested=Gui::MenuItem("Combine Into Mesh...");
            if(Gui::IsItemHovered())
                Gui::SetTooltip("The selected objects' meshes as one mesh per material (fewer draws).");
        }
        if(hasDelete)result.deleteRequested=Gui::MenuItem(deleteLabel);
        Gui::EndPopup();
    }
    Gui::PopID();
    return result;
}
EditorUiAssetCreateMenuResult GuiEditorUi::AssetWindowContextMenu(bool canPaste)
{
    EditorUiAssetCreateMenuResult result;
    if(Gui::BeginPopupContextWindow("##windowContext",
        GuiPopupFlags_MouseButtonRight|GuiPopupFlags_NoOpenOverItems)){
        if(Gui::BeginMenu("Create")){
            result.folderRequested=Gui::MenuItem("Folder");
            result.scriptRequested=Gui::MenuItem("Script");
            Gui::EndMenu();
        }
        result.pasteRequested = Gui::MenuItem("Paste", nullptr, false,
            canPaste);
        Gui::EndPopup();
    }
    return result;
}
EditorUiAssetItemMenuResult GuiEditorUi::AssetItemContextMenu(const char* assetPath,
    bool canPackMeshes, bool canExtractMeshes, bool isDirectory,
    bool canPaste, bool canExtractModelAssets)
{
    EditorUiAssetItemMenuResult result;
    // Hash the path contents: directory entries and their strings are rebuilt
    // each frame, so their addresses cannot identify a persistent popup.
    Gui::PushID(assetPath);
    if(Gui::BeginPopupContextItem("##assetItemContext"))
    {
        if (std::filesystem::path(assetPath).extension() == ".vmdtrack")
        {
            result.createTrackAnimationRequested = Gui::MenuItem("Create .anim...");
            Gui::Separator();
        }
        if (canExtractModelAssets)
        {
            result.extractModelAssetsRequested = Gui::MenuItem("Split into engine assets");
            if (Gui::IsItemHovered())
                Gui::SetTooltip("Extract available meshes, skeletons, animations, materials,\n"
                    "textures, poses, and tracks into a new folder beside the package.");
        }
        if (canPackMeshes) result.packMeshesRequested = Gui::MenuItem("Bundle meshes into rig pack");
        if (canExtractMeshes) result.extractMeshesRequested = Gui::MenuItem("Unbundle meshes from rig pack");
        if (canExtractModelAssets || canPackMeshes || canExtractMeshes) Gui::Separator();
        result.copyRequested = Gui::MenuItem("Copy");
        result.cutRequested = Gui::MenuItem("Cut");
        if (isDirectory)
            result.pasteRequested = Gui::MenuItem("Paste into Folder",
                nullptr, false, canPaste);
        Gui::Separator();
        result.renameRequested=Gui::MenuItem("Rename");
        result.deleteRequested=Gui::MenuItem(isDirectory ? "Delete Folder" : "Delete");
        Gui::EndPopup();
    }
    Gui::PopID();
    return result;
}
EditorUiTextEditResult GuiEditorUi::RenameText(const char* label,char* buffer,size_t size,bool focus)
{
    EditorUiTextEditResult result;
    if(focus)Gui::SetKeyboardFocusHere();
    result.submitted=Gui::InputText(label,buffer,size,
        GuiInputTextFlags_AutoSelectAll|GuiInputTextFlags_EnterReturnsTrue);
    result.deactivated=Gui::IsItemDeactivated();
    return result;
}
EditorUiPrefabMenuResult GuiEditorUi::PrefabOverrideMenu(const void* id,bool hasOverrides,bool canPaste,bool propertiesAction,bool openRequested)
{
    EditorUiPrefabMenuResult result;
    Gui::PushID(id);
    if (openRequested) Gui::OpenPopup("##prefabOverrides");
    if(Gui::BeginPopupContextItem("##prefabOverrides")){
        if (propertiesAction)
            result.propertiesRequested = Gui::MenuItem("Properties");
        if (propertiesAction) Gui::Separator();
        result.copyRequested=Gui::MenuItem("Copy");
        result.cutRequested=Gui::MenuItem("Cut");
        result.pasteRequested=Gui::MenuItem("Paste",nullptr,false,canPaste);
        Gui::Separator();
        result.editRequested=Gui::MenuItem("Edit Prefab");
        Gui::BeginDisabled(!hasOverrides);
        result.applyRequested=Gui::MenuItem("Apply Overrides to Prefab");
        result.applyAllRequested=Gui::MenuItem("Apply All to Prefab (Including Transform)");
        result.revertRequested=Gui::MenuItem("Revert Overrides");
        Gui::EndDisabled();
        Gui::Separator();
        result.unpackRequested=Gui::MenuItem("Unpack Prefab");
        result.combineRequested=Gui::MenuItem("Combine Into Mesh...");
        result.deleteRequested=Gui::MenuItem("Delete From Scene");
        Gui::EndPopup();
    }
    Gui::PopID();
    return result;
}
bool GuiEditorUi::BeginChild(const char*i){return Gui::BeginChild(i,{0,0},false,GuiWindowFlags_HorizontalScrollbar);} void GuiEditorUi::EndChild(){Gui::EndChild();}
bool GuiEditorUi::BeginChildRegion(const char* id, float height)
{
    return Gui::BeginChild(id, {0.f, height}, true);
}
bool GuiEditorUi::IsItemHovered()const{return Gui::IsItemHovered();} bool GuiEditorUi::IsItemClicked()const{return Gui::IsItemClicked()&&!Gui::IsItemToggledOpen();}
bool GuiEditorUi::IsItemDoubleClicked()const{return Gui::IsItemHovered()&&Gui::IsMouseDoubleClicked(GuiMouseButton_Left);}
bool GuiEditorUi::IsWindowBackgroundClicked()const{return Gui::IsMouseClicked(GuiMouseButton_Left)&&Gui::IsWindowHovered()&&!Gui::IsAnyItemHovered();}
bool GuiEditorUi::CopyShortcutPressed()const{return Gui::IsWindowFocused(GuiFocusedFlags_RootAndChildWindows)&&EditorKeyBindings::Get().Pressed(EditorCommand::Copy);}
bool GuiEditorUi::CutShortcutPressed()const{return Gui::IsWindowFocused(GuiFocusedFlags_RootAndChildWindows)&&EditorKeyBindings::Get().Pressed(EditorCommand::Cut);}
bool GuiEditorUi::PasteShortcutPressed()const{return Gui::IsWindowFocused(GuiFocusedFlags_RootAndChildWindows)&&EditorKeyBindings::Get().Pressed(EditorCommand::Paste);}
bool GuiEditorUi::DeleteShortcutPressed()const
{
    if(!Gui::IsWindowFocused(GuiFocusedFlags_RootAndChildWindows))return false;
    if(EditorKeyBindings::Get().IsCapturing()||Gui::GetIO().WantTextInput)return false;
    return Gui::IsKeyPressed(GuiKey_Delete,false)||Gui::IsKeyPressed(GuiKey_Backspace,false);
}
bool GuiEditorUi::IsMultiSelectModifierDown()const{return Gui::GetIO().KeyCtrl;}
bool GuiEditorUi::IsRangeSelectModifierDown()const{return Gui::GetIO().KeyShift;}
bool GuiEditorUi::BeginDragDropSource(){
    const GuiVec2 minimum=Gui::GetItemRectMin(),maximum=Gui::GetItemRectMax();
    GuiDrawList* rowDrawList=Gui::GetWindowDrawList();
    // Composite widgets such as AssetTile finish with EndGroup(). The UI gives
    // that group a zero ID whenever none of its children is the active item.
    // If another control in the same window is held (for example the asset
    // list/grid toggle), probing the group as a drag source otherwise asserts.
    // The null-ID path derives a temporary ID from the group's
    // rectangle and still returns false unless this item is actually dragged.
    if(!Gui::BeginDragDropSource(
        GuiDragDropFlags_SourceAllowNullID))return false;
    // Keep the source row visible as the item being moved while the
    // standard preview tooltip follows the pointer.
    rowDrawList->AddRectFilled(minimum,maximum,GUI_COL32(90,160,255,55));
    return true;
}
void GuiEditorUi::SetDragDropPayload(const char*t,const void*d,size_t s){Gui::SetDragDropPayload(t,d,s);}
void GuiEditorUi::EndDragDropSource(){Gui::EndDragDropSource();}
bool GuiEditorUi::BeginDragDropTarget(){return Gui::BeginDragDropTarget();}
const void* GuiEditorUi::AcceptDragDropPayload(const char*t,size_t*s){const GuiPayload*p=Gui::AcceptDragDropPayload(t);if(!p)return nullptr;if(s)*s=static_cast<size_t>(p->DataSize);return p->Data;}
EditorUiDragDropPayloadResult GuiEditorUi::InspectDragDropPayload(const char*t){EditorUiDragDropPayloadResult r;const GuiPayload*p=Gui::AcceptDragDropPayload(t,GuiDragDropFlags_AcceptBeforeDelivery|GuiDragDropFlags_AcceptNoDrawDefaultRect);if(p){r.data=p->Data;r.size=static_cast<size_t>(p->DataSize);r.delivered=p->IsDelivery();}return r;}
EditorUiDragDropPayloadResult GuiEditorUi::WindowDragDropTarget(const char*t)
{
    EditorUiDragDropPayloadResult result;
    if(!Gui::BeginWindowDropTarget("##windowAssetDrop"))return result;
    const GuiPayload* payload=Gui::AcceptDragDropPayload(t,
        GuiDragDropFlags_AcceptBeforeDelivery|GuiDragDropFlags_AcceptNoDrawDefaultRect);
    if(payload){
        const auto* bytes=static_cast<const unsigned char*>(payload->Data);
        m_dropResultPayload.assign(bytes,bytes+payload->DataSize);
        result.data=m_dropResultPayload.data();
        result.size=m_dropResultPayload.size();
        result.delivered=payload->IsDelivery()||!Gui::IsMouseDown(GuiMouseButton_Left);
    }
    Gui::EndDragDropTarget();
    return result;
}
void GuiEditorUi::EndDragDropTarget(){Gui::EndDragDropTarget();}
void GuiEditorUi::SetClipboardText(const char*t){Gui::SetClipboardText(t);} void GuiEditorUi::ScrollToBottom(){Gui::SetScrollHereY(1.f);}
bool GuiEditorUi::BeginTabBar(const char*i){return Gui::BeginTabBar(i);} void GuiEditorUi::EndTabBar(){Gui::EndTabBar();}
bool GuiEditorUi::BeginTab(const char*l){return Gui::BeginTabItem(l);} void GuiEditorUi::EndTab(){Gui::EndTabItem();}
bool GuiEditorUi::BeginTable(const char* id,int columns){return Gui::BeginTable(id,columns,GuiTableFlags_Borders|GuiTableFlags_RowBg|GuiTableFlags_Resizable|GuiTableFlags_SizingStretchProp);}
void GuiEditorUi::TableSetupColumn(const char* label){Gui::TableSetupColumn(label);}
void GuiEditorUi::TableSetupCompactColumn(const char* label){Gui::TableSetupColumn(label,GuiTableColumnFlags_WidthFixed,Gui::Px(28.f));}
void GuiEditorUi::TableHeadersRow(){Gui::TableHeadersRow();}
void GuiEditorUi::TableNextRow(){Gui::TableNextRow();}
void GuiEditorUi::TableNextColumn(){Gui::TableNextColumn();}
void GuiEditorUi::EndTable(){Gui::EndTable();}
bool GuiEditorUi::BindingColumnHeader(const char* id,const char* label,bool canDelete)
{
    Gui::PushID(id);Gui::TextUnformatted(label);bool remove=false;
    if(Gui::BeginPopupContextItem("##bindingColumnMenu"))
    {
        if(Gui::MenuItem("Delete binding column",nullptr,false,canDelete))remove=true;
        if(!canDelete&&Gui::IsItemHovered(GuiHoveredFlags_AllowWhenDisabled))
            Gui::SetTooltip("At least one binding column is required.");
        Gui::EndPopup();
    }
    Gui::PopID();return remove;
}
bool GuiEditorUi::AddBindingColumnHeader(const char* id)
{
    Gui::PushID(id);const bool add=Gui::SmallButton("+");
    if(Gui::IsItemHovered())Gui::SetTooltip("Add another binding column");
    Gui::PopID();return add;
}
bool GuiEditorUi::KeyBindingInput(const char* id,const char* display,std::string* key,bool* control,bool* shift,bool* alt)
{
    if(!key||!control||!shift||!alt)return false;
    const GuiID captureId=Gui::GetID(id);
    const bool capturing=m_bindingCaptureId==captureId;
    const std::string buttonLabel=std::string(capturing?"Press a key...":display)+"##"+id;
    const bool activated=Gui::Button(buttonLabel.c_str(),{-1.f,0.f});
    if(activated)m_bindingCaptureId=captureId;
    bool changed=false;
    if(m_bindingCaptureId==captureId&&!activated)
    {
        if(Gui::IsKeyPressed(GuiKey_Escape,false))m_bindingCaptureId=0;
        else if(Gui::IsKeyPressed(GuiKey_Delete,false)||Gui::IsKeyPressed(GuiKey_Backspace,false))
        {
            key->clear();*control=*shift=*alt=false;m_bindingCaptureId=0;changed=true;
        }
        else
        {
            const GuiIO& io=Gui::GetIO();
            const char* mouseName=nullptr;
            if(Gui::IsMouseClicked(GuiMouseButton_Left,false))mouseName="Mouse Left";
            else if(Gui::IsMouseClicked(GuiMouseButton_Right,false))mouseName="Mouse Right";
            else if(Gui::IsMouseClicked(GuiMouseButton_Middle,false))mouseName="Mouse Middle";
            else if(Gui::IsMouseClicked(3,false))mouseName="Mouse X1";
            else if(Gui::IsMouseClicked(4,false))mouseName="Mouse X2";
            else if(io.MouseWheel!=0.f)mouseName="Mouse Wheel";
            if(mouseName)
            {
                *key=mouseName;*control=io.KeyCtrl;*shift=io.KeyShift;*alt=io.KeyAlt;
                m_bindingCaptureId=0;changed=true;
            }
            else
            {
                for(int value=GuiKey_NamedKey_BEGIN;value<GuiKey_NamedKey_END;++value)
                {
                    const GuiKey candidate=static_cast<GuiKey>(value);
                    if(candidate==GuiKey_LeftCtrl||candidate==GuiKey_RightCtrl||candidate==GuiKey_LeftShift||candidate==GuiKey_RightShift||candidate==GuiKey_LeftAlt||candidate==GuiKey_RightAlt||!Gui::IsKeyPressed(candidate,false))continue;
                    const char* name=Gui::GetKeyName(candidate);if(!name||!*name)continue;
                    *key=name;*control=io.KeyCtrl;*shift=io.KeyShift;*alt=io.KeyAlt;
                    m_bindingCaptureId=0;changed=true;break;
                }
            }
        }
    }
    EditorKeyBindings::Get().SetCapturing(m_bindingCaptureId!=0);
    return changed;
}
void GuiEditorUi::CancelKeyBindingCapture(){m_bindingCaptureId=0;EditorKeyBindings::Get().SetCapturing(false);}
void GuiEditorUi::BeginDisabled(bool d){Gui::BeginDisabled(d);} void GuiEditorUi::EndDisabled(){Gui::EndDisabled();}
bool GuiEditorUi::Combo(const char*l,int*s,const char*const*i,int c)
{
    const GuiStyle& style=Gui::GetStyle();
    Gui::PushStyleVar(GuiStyleVar_FramePadding,{style.FramePadding.x,2.f});
    const bool changed=InspectorField(l,[&](const char* id){return Gui::Combo(id,s,i,c);});
    Gui::PopStyleVar();
    return changed;
}
void GuiEditorUi::SetNextItemWidth(float width){Gui::SetNextItemWidth(width);}
void GuiEditorUi::Tooltip(const char*t){Gui::DescribeItem(t);if(Gui::IsItemHovered(GuiHoveredFlags_AllowWhenDisabled))Gui::SetTooltip("%s",t);}
void GuiEditorUi::Progress(float f,const char*o){Gui::ProgressBar(f,{-1,0},o);}
void GuiEditorUi::PercentageGrid(const char* id,
    const EditorUiPercentageSegment* segments,size_t segmentCount,float requestedWidth)
{
    const float width=requestedWidth>0.f?requestedWidth:Gui::GetContentRegionAvail().x;
    const float gap=2.f;
    const float cell=std::max(2.f,(width-gap*9.f)/10.f);
    const float actualWidth=cell*10.f+gap*9.f;
    const float height=actualWidth;
    const GuiVec2 origin=Gui::GetCursorScreenPos();
    Gui::InvisibleButton(id,{actualWidth,height});
    // Reserve layout and the item ID even when clipped, but do not tessellate
    // hundreds of rounded cells outside the visible panel area.
    if (!Gui::IsItemVisible()) return;
    GuiDrawList* draw=Gui::GetWindowDrawList();
    const GuiU32 empty=Gui::GetColorU32(GuiCol_FrameBg);
    const GuiU32 border=Gui::GetColorU32(GuiCol_Border);
    struct CellFill
    {
        float r=0.f,g=0.f,b=0.f,a=0.f;
        float coverage=0.f;
    };
    std::array<CellFill,100> fills{};
    float cursor=0.f;
    for(size_t segment=0;segment<segmentCount&&cursor<100.f;++segment)
    {
        const float amount=std::clamp(segments[segment].percentage,0.f,100.f-cursor);
        const float end=cursor+amount;
        const int first=std::clamp(static_cast<int>(std::floor(cursor)),0,99);
        const int last=std::clamp(static_cast<int>(std::ceil(end))-1,0,99);
        for(int index=first;index<=last&&amount>0.f;++index)
        {
            const float overlap=std::max(0.f,std::min(end,static_cast<float>(index+1))-
                std::max(cursor,static_cast<float>(index)));
            CellFill& fill=fills[index];
            fill.r+=segments[segment].color.r*overlap;
            fill.g+=segments[segment].color.g*overlap;
            fill.b+=segments[segment].color.b*overlap;
            fill.a+=segments[segment].color.a*overlap;
            fill.coverage+=overlap;
        }
        cursor=end;
    }
    const GuiVec4 background=Gui::GetStyleColorVec4(GuiCol_FrameBg);
    for(int index=0;index<100;++index)
    {
        const int row=9-index/10;
        const int column=index%10;
        const GuiVec2 minimum{origin.x+column*(cell+gap),origin.y+row*(cell+gap)};
        const GuiVec2 maximum{minimum.x+cell,minimum.y+cell};
        GuiU32 color=empty;
        const CellFill& fill=fills[index];
        if(fill.coverage>0.f)
        {
            const float coverage=std::clamp(fill.coverage,0.f,1.f);
            const float inverse=1.f-coverage;
            // A partially occupied cell fades continuously from its normal
            // background. Category boundaries blend by their share of the cell.
            color=Gui::ColorConvertFloat4ToU32({
                background.x*inverse+fill.r,
                background.y*inverse+fill.g,
                background.z*inverse+fill.b,
                background.w*inverse+fill.a
            });
        }
        draw->AddRectFilled(minimum,maximum,color,cell*.16f);
        draw->AddRect(minimum,maximum,border,cell*.16f);
    }
    int hoveredCell=-1;
    if(Gui::IsItemHovered())
    {
        const GuiVec2 mouse=Gui::GetIO().MousePos;
        const float localX=mouse.x-origin.x;
        const float localY=mouse.y-origin.y;
        const int column=static_cast<int>(localX/(cell+gap));
        const int visualRow=static_cast<int>(localY/(cell+gap));
        if(column>=0&&column<10&&visualRow>=0&&visualRow<10&&
            localX-column*(cell+gap)<=cell&&localY-visualRow*(cell+gap)<=cell)
        {
            hoveredCell=(9-visualRow)*10+column;
            const GuiVec2 minimum{origin.x+column*(cell+gap),
                origin.y+visualRow*(cell+gap)};
            const GuiVec2 maximum{minimum.x+cell,minimum.y+cell};
            draw->AddRect(minimum,maximum,
                Gui::GetColorU32(GuiCol_Text),cell*.16f,0,2.f);
        }

        Gui::BeginTooltip();
        if(hoveredCell>=0)
        {
            Gui::Text("Cell %d  |  %d%% - %d%%",hoveredCell+1,
                hoveredCell,hoveredCell+1);
            Gui::TextDisabled("Occupied %.1f%% of this cell",
                std::clamp(fills[hoveredCell].coverage,0.f,1.f)*100.f);
            float segmentStart=0.f;
            for(size_t index=0;index<segmentCount&&segmentStart<100.f;++index)
            {
                const float amount=std::clamp(segments[index].percentage,
                    0.f,100.f-segmentStart);
                const float segmentEnd=segmentStart+amount;
                const float overlap=std::max(0.f,
                    std::min(segmentEnd,static_cast<float>(hoveredCell+1))-
                    std::max(segmentStart,static_cast<float>(hoveredCell)));
                if(overlap>0.f)
                {
                    const EditorUiColor& value=segments[index].color;
                    Gui::ColorButton("##cellLegend",
                        {value.r,value.g,value.b,value.a},
                        GuiColorEditFlags_NoTooltip|GuiColorEditFlags_NoDragDrop,
                        {9.f,9.f});
                    Gui::SameLine();
                    Gui::Text("%s  %.2f%% overall (%.0f%% of cell)",
                        segments[index].label?segments[index].label:"Usage",
                        overlap,overlap*100.f);
                }
                segmentStart=segmentEnd;
            }
            Gui::Separator();
        }
        float total=0.f;
        for(size_t index=0;index<segmentCount;++index)
        {
            total+=std::max(0.f,segments[index].percentage);
            const EditorUiColor& value=segments[index].color;
            Gui::ColorButton("##legend",{value.r,value.g,value.b,value.a},
                GuiColorEditFlags_NoTooltip|GuiColorEditFlags_NoDragDrop,{9.f,9.f});
            Gui::SameLine();
            Gui::Text("%s  %.1f%%",segments[index].label?segments[index].label:"Usage",
                segments[index].percentage);
        }
        if(segmentCount>1)Gui::TextDisabled("Combined: %.1f%%",std::min(total,100.f));
        Gui::TextDisabled("10 x 10  |  1%% per cell");
        Gui::EndTooltip();
    }
}
float GuiEditorUi::FrameRate() const{return Gui::GetIO().Framerate;}
void GuiEditorUi::UsageHistory(const char* id,const float* values,size_t count,
    float minimum,float maximum,EditorUiColor color,float requestedWidth,float height)
{
    const float width=requestedWidth>0.f?requestedWidth:Gui::GetContentRegionAvail().x;
    const GuiVec2 origin=Gui::GetCursorScreenPos();
    Gui::InvisibleButton(id,{width,height});
    if (!Gui::IsItemVisible()) return;
    GuiDrawList* draw=Gui::GetWindowDrawList();
    draw->AddRectFilled(origin,{origin.x+width,origin.y+height},Gui::GetColorU32(GuiCol_FrameBg),3.f);
    const GuiU32 grid=Gui::GetColorU32(GuiCol_Border);
    for(int line=1;line<4;++line)
    {
        const float y=origin.y+height*line/4.f;
        draw->AddLine({origin.x,y},{origin.x+width,y},grid);
    }
    const GuiU32 plot=Gui::ColorConvertFloat4ToU32({color.r,color.g,color.b,color.a});
    if(values&&count>1&&maximum>minimum)
    {
        for(size_t index=1;index<count;++index)
        {
            const float first=std::clamp((values[index-1]-minimum)/(maximum-minimum),0.f,1.f);
            const float second=std::clamp((values[index]-minimum)/(maximum-minimum),0.f,1.f);
            const float x0=origin.x+width*static_cast<float>(index-1)/static_cast<float>(count-1);
            const float x1=origin.x+width*static_cast<float>(index)/static_cast<float>(count-1);
            draw->AddLine({x0,origin.y+height*(1.f-first)},
                {x1,origin.y+height*(1.f-second)},plot,2.f);
        }
    }
    draw->AddRect(origin,{origin.x+width,origin.y+height},grid,3.f);
    if(Gui::IsItemHovered()&&values&&count)
    {
        const float localX=std::clamp(Gui::GetIO().MousePos.x-origin.x,0.f,width);
        const size_t sample=count>1?std::min(count-1,static_cast<size_t>(std::round(
            localX/width*static_cast<float>(count-1)))):0;
        const float x=count>1?origin.x+width*static_cast<float>(sample)/
            static_cast<float>(count-1):origin.x+width;
        const float normalized=maximum>minimum?std::clamp(
            (values[sample]-minimum)/(maximum-minimum),0.f,1.f):0.f;
        const float y=origin.y+height*(1.f-normalized);
        draw->AddLine({x,origin.y},{x,origin.y+height},
            Gui::GetColorU32(GuiCol_TextDisabled),1.f);
        draw->AddCircleFilled({x,y},4.f,plot);
        draw->AddCircle({x,y},4.f,Gui::GetColorU32(GuiCol_Text),0,1.5f);
        Gui::BeginTooltip();
        Gui::Text("Sample %zu of %zu",sample+1,count);
        Gui::Text("Value %.2f",values[sample]);
        Gui::TextDisabled("Current %.2f  |  Range %.0f - %.0f",
            values[count-1],minimum,maximum);
        Gui::EndTooltip();
    }
}
void GuiEditorUi::DrawImage(void*tex,float w,float h){Gui::Image(static_cast<GuiTextureID>(reinterpret_cast<uintptr_t>(tex)),{w,h});}
void GuiEditorUi::DrawImageRegion(void*tex,float w,float h,float u0,float v0,float u1,float v1){Gui::Image(static_cast<GuiTextureID>(reinterpret_cast<uintptr_t>(tex)),{w,h},{u0,v0},{u1,v1});}
void GuiEditorUi::DrawCircularImage(void* tex,float diameter,EditorUiColor border)
{
    const GuiVec2 minimum=Gui::GetCursorScreenPos();
    const GuiVec2 maximum{minimum.x+diameter,minimum.y+diameter};
    Gui::InvisibleButton("##circularImage",{diameter,diameter});
    GuiDrawList* draw=Gui::GetWindowDrawList();
    const GuiTextureID texture=static_cast<GuiTextureID>(reinterpret_cast<uintptr_t>(tex));
    draw->AddImageRounded(texture,minimum,maximum,{0,0},{1,1},GUI_COL32_WHITE,
        diameter*0.5f,GuiDrawFlags_RoundCornersAll);
    draw->AddCircle({minimum.x+diameter*0.5f,minimum.y+diameter*0.5f},
        diameter*0.5f-0.5f,Gui::ColorConvertFloat4ToU32(
            {border.r,border.g,border.b,border.a}),0,1.25f);
}
EditorUiViewportInput GuiEditorUi::Viewport(void* texture,float aspect,EditorUiColor bg)
{
    EditorUiViewportInput out;
    const GuiVec2 contentOrigin = Gui::GetCursorPos();
    const GuiVec2 available = Gui::GetContentRegionAvail();
    if (available.x <= 1.f || available.y <= 1.f) return out;

    GuiVec2 size = available;
    GuiVec2 position{0.f, 0.f};
    if (aspect > 0.f)
    {
        const float availableAspect = available.x / available.y;
        if (availableAspect > aspect)
        {
            size.x = available.y * aspect;
            position.x = (available.x - size.x) * 0.5f;
        }
        else
        {
            size.y = available.x / aspect;
            position.y = (available.y - size.y) * 0.5f;
        }
    }
    if (size.x < available.x || size.y < available.y)
    {
        const GuiVec2 cursor = Gui::GetCursorScreenPos();
        Gui::GetWindowDrawList()->AddRectFilled(cursor,
            {cursor.x + available.x, cursor.y + available.y},
            Gui::GetColorU32({bg.r, bg.g, bg.b, bg.a}));
    }

    out.available = {size.x, size.y};
    Gui::SetCursorPos({contentOrigin.x + position.x,
        contentOrigin.y + position.y});
    Gui::Image(static_cast<GuiTextureID>(
        reinterpret_cast<uintptr_t>(texture)), size);
    const GuiVec2 minimum = Gui::GetItemRectMin();
    const GuiVec2 maximum = Gui::GetItemRectMax();
    out.screenMin = {minimum.x, minimum.y};
    out.screenMax = {maximum.x, maximum.y};
    const GuiVec2 mouse = Gui::GetIO().MousePos;
    out.mousePosInViewport = {mouse.x - minimum.x, mouse.y - minimum.y};
    m_viewportScreenMin = {minimum.x, minimum.y};
    m_viewportScreenMax = {maximum.x, maximum.y};

    out.hovered = Gui::IsItemHovered(
        GuiHoveredFlags_AllowWhenBlockedByActiveItem);
    out.rawLeftClicked = out.hovered &&
        Gui::IsMouseClicked(GuiMouseButton_Left, false);
    out.leftDown = Gui::IsMouseDown(GuiMouseButton_Left);
    out.leftReleased = Gui::IsMouseReleased(GuiMouseButton_Left);
    // Window turns Alt with the left button into the right one (trackpads). A game gets the button really held.
    const auto held = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
    out.leftHeld = out.leftDown || (Gui::IsMouseDown(GuiMouseButton_Right) && held(VK_LBUTTON) && !held(VK_RBUTTON));
    const bool anyMouseDown = out.leftDown ||
        Gui::IsMouseDown(GuiMouseButton_Right) ||
        Gui::IsMouseDown(GuiMouseButton_Middle);
    const bool mousePressed = Gui::IsMouseClicked(GuiMouseButton_Left) ||
        Gui::IsMouseClicked(GuiMouseButton_Right) ||
        Gui::IsMouseClicked(GuiMouseButton_Middle);
    if (out.hovered && mousePressed)
        m_capturedViewportTexture = texture;
    const bool ownsDrag = m_capturedViewportTexture == texture;
    out.viewportDragActive = ownsDrag;

    if (out.hovered || ownsDrag)
    {
        const GuiVec2 delta = Gui::GetIO().MouseDelta;
        out.mouseDelta = {delta.x, delta.y};
        auto& bindings = EditorKeyBindings::Get();
        out.mouseWheel = out.hovered
            ? bindings.Wheel(EditorCommand::ViewportZoom) : 0.f;
        out.flyWheel = out.hovered
            ? bindings.Wheel(EditorCommand::ViewportFly) : 0.f;
        out.rightDown = bindings.Down(EditorCommand::ViewportPan);
        out.middleDown = bindings.Down(EditorCommand::ViewportOrbit);
        out.zoomDragDown = bindings.Down(EditorCommand::ViewportZoom);
        out.leftClicked = out.hovered &&
            bindings.Pressed(EditorCommand::ViewportSelect);
    }
    if (Gui::IsWindowFocused(GuiFocusedFlags_RootAndChildWindows))
    {
        auto& bindings = EditorKeyBindings::Get();
        const float keyPanStep = 500.f * Gui::GetIO().DeltaTime;
        if (bindings.Down(EditorCommand::ViewportMoveLeft))
            out.keyPanDX += keyPanStep;
        if (bindings.Down(EditorCommand::ViewportMoveRight))
            out.keyPanDX -= keyPanStep;
        if (bindings.Down(EditorCommand::ViewportMoveForward))
            out.keyDolly += keyPanStep;
        if (bindings.Down(EditorCommand::ViewportMoveBackward))
            out.keyDolly -= keyPanStep;
    }
    if (!anyMouseDown)
        m_capturedViewportTexture = nullptr;
    return out;
}
namespace
{
GuiU32 ViewportColor(EditorUiColor color)
{
    return Gui::ColorConvertFloat4ToU32({color.r,color.g,color.b,color.a});
}
}
void GuiEditorUi::DrawViewportLine(EditorUiVec2 a,EditorUiVec2 b,EditorUiColor color,float thickness)
{
    GuiDrawList* draw=Gui::GetWindowDrawList();draw->PushClipRect({m_viewportScreenMin.x,m_viewportScreenMin.y},{m_viewportScreenMax.x,m_viewportScreenMax.y},true);draw->AddLine({m_viewportScreenMin.x+a.x,m_viewportScreenMin.y+a.y},{m_viewportScreenMin.x+b.x,m_viewportScreenMin.y+b.y},ViewportColor(color),thickness);draw->PopClipRect();
}
void GuiEditorUi::DrawViewportTriangle(EditorUiVec2 a,EditorUiVec2 b,EditorUiVec2 c,EditorUiColor color)
{
    GuiDrawList* draw=Gui::GetWindowDrawList();draw->PushClipRect({m_viewportScreenMin.x,m_viewportScreenMin.y},{m_viewportScreenMax.x,m_viewportScreenMax.y},true);draw->AddTriangleFilled({m_viewportScreenMin.x+a.x,m_viewportScreenMin.y+a.y},{m_viewportScreenMin.x+b.x,m_viewportScreenMin.y+b.y},{m_viewportScreenMin.x+c.x,m_viewportScreenMin.y+c.y},ViewportColor(color));draw->PopClipRect();
}
void GuiEditorUi::DrawViewportQuad(const EditorUiVec2 (&corners)[4], EditorUiColor color)
{
    GuiDrawList* draw = Gui::GetWindowDrawList();
    const auto at = [&](const EditorUiVec2& corner) { return GuiVec2(m_viewportScreenMin.x + corner.x, m_viewportScreenMin.y + corner.y); };
    draw->PushClipRect({ m_viewportScreenMin.x, m_viewportScreenMin.y }, { m_viewportScreenMax.x, m_viewportScreenMax.y }, true);
    draw->AddQuadFilled(at(corners[0]), at(corners[1]), at(corners[2]), at(corners[3]), ViewportColor(color));
    draw->PopClipRect();
}
void GuiEditorUi::DrawViewportCircle(EditorUiVec2 center,float radius,EditorUiColor color,bool filled,float thickness)
{
    GuiDrawList* draw=Gui::GetWindowDrawList();draw->PushClipRect({m_viewportScreenMin.x,m_viewportScreenMin.y},{m_viewportScreenMax.x,m_viewportScreenMax.y},true);const GuiVec2 point{m_viewportScreenMin.x+center.x,m_viewportScreenMin.y+center.y};if(filled)draw->AddCircleFilled(point,radius,ViewportColor(color));else draw->AddCircle(point,radius,ViewportColor(color),0,thickness);draw->PopClipRect();
}
void GuiEditorUi::DrawViewportText(EditorUiVec2 position,const char* text,EditorUiColor color)
{
    GuiDrawList* draw=Gui::GetWindowDrawList();draw->PushClipRect({m_viewportScreenMin.x,m_viewportScreenMin.y},{m_viewportScreenMax.x,m_viewportScreenMax.y},true);draw->AddText({m_viewportScreenMin.x+position.x,m_viewportScreenMin.y+position.y},ViewportColor(color),text?text:"");draw->PopClipRect();
}
EditorUiUvMapResult GuiEditorUi::UvMapEditor(const char* id, float* uvPairs,
    size_t vertexCount, const uint32_t* indices, size_t indexCount,
    int* selectedVertex, float size)
{
    EditorUiUvMapResult result;
    if (!uvPairs || !selectedVertex || vertexCount == 0)
        return result;
    size = std::max(size, 96.f);
    Gui::PushID(id ? id : "UVMap");
    Gui::TextUnformatted("UV Map (U/V in 0..1; drag the selected vertex)");
    const GuiVec2 canvasSize(size, size);
    Gui::InvisibleButton("##UVMapCanvas", canvasSize);
    const GuiVec2 minimum = Gui::GetItemRectMin();
    const GuiVec2 maximum = Gui::GetItemRectMax();
    const bool hovered = Gui::IsItemHovered();
    const GuiVec2 mouse = Gui::GetIO().MousePos;
    const auto pointFor = [&](size_t vertex)
    {
        const float u = uvPairs[vertex * 2];
        const float v = uvPairs[vertex * 2 + 1];
        return GuiVec2(minimum.x + std::clamp(u, 0.f, 1.f) * size,
            minimum.y + (1.f - std::clamp(v, 0.f, 1.f)) * size);
    };
    GuiDrawList* draw = Gui::GetWindowDrawList();
    draw->PushClipRect(minimum, maximum, true);
    draw->AddRectFilled(minimum, maximum, Gui::GetColorU32(GuiCol_FrameBg));
    const GuiU32 gridColor = Gui::GetColorU32(GuiCol_Border);
    for (int division = 0; division <= 10; ++division)
    {
        const float fraction = static_cast<float>(division) / 10.f;
        const float x = minimum.x + fraction * size;
        const float y = minimum.y + fraction * size;
        draw->AddLine({ x, minimum.y }, { x, maximum.y }, gridColor);
        draw->AddLine({ minimum.x, y }, { maximum.x, y }, gridColor);
    }
    draw->AddRect(minimum, maximum, Gui::GetColorU32(GuiCol_Border));
    const size_t drawVertexCount = std::min<size_t>(vertexCount, 100000);
    const size_t elementCount = indices && indexCount
        ? indexCount : drawVertexCount;
    const size_t triangleCount = std::min<size_t>(elementCount / 3, 100000);
    const GuiU32 edgeColor = Gui::GetColorU32(GuiCol_TextDisabled);
    const auto drawTriangle = [&](uint32_t first, uint32_t second, uint32_t third)
    {
        if (first >= drawVertexCount || second >= drawVertexCount ||
            third >= drawVertexCount)
            return;
        draw->AddLine(pointFor(first), pointFor(second), edgeColor);
        draw->AddLine(pointFor(second), pointFor(third), edgeColor);
        draw->AddLine(pointFor(third), pointFor(first), edgeColor);
    };
    for (size_t triangle = 0; triangle < triangleCount; ++triangle)
    {
        const size_t base = triangle * 3;
        drawTriangle(indices && indexCount ? indices[base]
                : static_cast<uint32_t>(base),
            indices && indexCount ? indices[base + 1]
                : static_cast<uint32_t>(base + 1),
            indices && indexCount ? indices[base + 2]
                : static_cast<uint32_t>(base + 2));
    }
    const size_t selectableCount = std::min<size_t>(vertexCount, 100000);
    if (hovered && Gui::IsMouseClicked(GuiMouseButton_Left))
    {
        float nearestDistanceSquared = 100.f;
        int nearest = -1;
        for (size_t vertex = 0; vertex < selectableCount; ++vertex)
        {
            const GuiVec2 point = pointFor(vertex);
            const float dx = point.x - mouse.x;
            const float dy = point.y - mouse.y;
            const float distanceSquared = dx * dx + dy * dy;
            if (distanceSquared <= nearestDistanceSquared)
            {
                nearestDistanceSquared = distanceSquared;
                nearest = static_cast<int>(vertex);
            }
        }
        if (nearest >= 0 && nearest != *selectedVertex)
        {
            *selectedVertex = nearest;
            result.selectionChanged = true;
        }
    }
    if (*selectedVertex >= 0 &&
        static_cast<size_t>(*selectedVertex) < selectableCount)
    {
        if (hovered && Gui::IsMouseDown(GuiMouseButton_Left) &&
            Gui::IsItemActive())
        {
            const float u = std::clamp((mouse.x - minimum.x) / size, 0.f, 1.f);
            const float v = std::clamp(1.f - (mouse.y - minimum.y) / size,
                0.f, 1.f);
            float& oldU = uvPairs[static_cast<size_t>(*selectedVertex) * 2];
            float& oldV = uvPairs[static_cast<size_t>(*selectedVertex) * 2 + 1];
            if (oldU != u || oldV != v)
            {
                oldU = u;
                oldV = v;
                result.coordinatesChanged = true;
            }
        }
        draw->AddCircleFilled(pointFor(static_cast<size_t>(*selectedVertex)),
            5.f, Gui::GetColorU32(GuiCol_PlotHistogram));
    }
    draw->PopClipRect();
    Gui::PopID();
    return result;
}
void GuiEditorUi::FocusWindow(const char*t){Gui::SetWindowFocus(t);}
void GuiEditorUi::DockWindowToArea(const char* title, EditorPanelDockArea area)
{
    Gui::DockWindowToArea(title, static_cast<int>(area));
}
}
