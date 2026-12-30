#pragma once

#include "Core/UI/Gui/GuiTypes.h"
#include <functional>
#include <string>
#include <vector>

#if defined(__clang__) || defined(__GNUC__)
#define GUI_FORMAT(INDEX) __attribute__((format(printf, INDEX, INDEX + 1)))
#else
#define GUI_FORMAT(INDEX)
#endif

// The immediate-mode UI that editor code draws with, whichever UI package runs (EditorUiPackages.h; the
// engine's is Base). Names and call shapes follow Dear ImGui, so its documentation helps; its code is not used.
namespace Engine
{
struct GuiIO
{
    bool KeyCtrl = false, KeyShift = false, KeyAlt = false;
    bool WantTextInput = false;
    GuiVec2 MousePos, MouseDelta;
    float MouseWheel = 0.f;
    float DeltaTime = 0.f;
    float Framerate = 0.f;
    GuiVec2 MouseClickedPos[3];             // where each button went down
    float MouseDragMaxDistanceSqr[3] = {};  // farthest from there while it is held
    float MouseDragThreshold = 6.f;
};

struct GuiStyle
{
    GuiVec2 FramePadding, ItemSpacing, ItemInnerSpacing, WindowPadding;
    float FrameRounding = 0.f, IndentSpacing = 0.f;
};

struct GuiPayload
{
    const void* Data = nullptr;
    int DataSize = 0;
    bool Delivery = false;                  // the mouse button was released over the target
    bool IsDelivery() const { return Delivery; }
};

struct GuiWindowInfo
{
    bool docked = false;
    bool saved = false;                     // in the user's layout file
    GuiVec2 size;
};

struct GuiViewport
{
    GuiVec2 Pos, Size, WorkPos, WorkSize;
    void* PlatformHandleRaw = nullptr;      // HWND
};

// The font in use; only good for the calls below and GuiDrawList::AddText.
struct GuiFont
{
    bool IsGlyphInFont(GuiWchar codepoint) const;
    GuiVec2 CalcTextSizeA(float size, float maxWidth, float wrapWidth, const char* text) const;
};

class GuiDrawList
{
public:
    virtual ~GuiDrawList() = default;
    virtual void PushClipRect(const GuiVec2& minimum, const GuiVec2& maximum, bool intersect = false) = 0;
    virtual void PopClipRect() = 0;
    virtual GuiVec2 GetClipRectMin() const = 0;
    virtual GuiVec2 GetClipRectMax() const = 0;
    virtual void AddLine(const GuiVec2& from, const GuiVec2& to, GuiU32 color, float thickness = 1.f) = 0;
    virtual void AddRect(const GuiVec2& minimum, const GuiVec2& maximum, GuiU32 color, float rounding = 0.f,
        GuiDrawFlags flags = 0, float thickness = 1.f) = 0;
    virtual void AddRectFilled(const GuiVec2& minimum, const GuiVec2& maximum, GuiU32 color, float rounding = 0.f,
        GuiDrawFlags flags = 0) = 0;
    virtual void AddRectFilledMultiColor(const GuiVec2& minimum, const GuiVec2& maximum, GuiU32 topLeft, GuiU32 topRight,
        GuiU32 bottomRight, GuiU32 bottomLeft) = 0;
    virtual void AddCircle(const GuiVec2& center, float radius, GuiU32 color, int segments = 0, float thickness = 1.f) = 0;
    virtual void AddCircleFilled(const GuiVec2& center, float radius, GuiU32 color, int segments = 0) = 0;
    virtual void AddPolyline(const GuiVec2* points, int count, GuiU32 color, GuiDrawFlags flags, float thickness) = 0;
    virtual void AddConvexPolyFilled(const GuiVec2* points, int count, GuiU32 color) = 0;
    virtual void AddText(const GuiFont* font, float size, const GuiVec2& position, GuiU32 color, const char* begin,
        const char* end = nullptr) = 0;
    // Turned a quarter to the left, around its middle.
    virtual void AddTextUpwards(const GuiVec2& center, GuiU32 color, const char* text) = 0;
    virtual void AddImage(GuiTextureID texture, const GuiVec2& minimum, const GuiVec2& maximum, const GuiVec2& uv0 = {},
        const GuiVec2& uv1 = { 1.f, 1.f }, GuiU32 color = 0xFFFFFFFFu) = 0;
    virtual void AddImageRounded(GuiTextureID texture, const GuiVec2& minimum, const GuiVec2& maximum, const GuiVec2& uv0,
        const GuiVec2& uv1, GuiU32 color, float rounding, GuiDrawFlags flags = 0) = 0;
    // Angles in radians, clockwise from the right.
    void AddArc(const GuiVec2& center, float radius, float from, float to, GuiU32 color, float thickness = 1.f);
    void AddEllipse(const GuiVec2& center, const GuiVec2& radius, GuiU32 color, float thickness = 1.f);
    void AddTriangle(const GuiVec2& a, const GuiVec2& b, const GuiVec2& c, GuiU32 color, float thickness = 1.f)
    { const GuiVec2 points[] = { a, b, c }; AddPolyline(points, 3, color, GuiDrawFlags_Closed, thickness); }
    void AddText(const GuiVec2& position, GuiU32 color, const char* begin, const char* end = nullptr)
    { AddText(nullptr, 0.f, position, color, begin, end); }
    void AddTriangleFilled(const GuiVec2& a, const GuiVec2& b, const GuiVec2& c, GuiU32 color)
    { const GuiVec2 points[] = { a, b, c }; AddConvexPolyFilled(points, 3, color); }
    void AddQuadFilled(const GuiVec2& a, const GuiVec2& b, const GuiVec2& c, const GuiVec2& d, GuiU32 color)
    { const GuiVec2 points[] = { a, b, c, d }; AddConvexPolyFilled(points, 4, color); }
    void AddQuad(const GuiVec2& a, const GuiVec2& b, const GuiVec2& c, const GuiVec2& d, GuiU32 color, float thickness = 1.f)
    { const GuiVec2 points[] = { a, b, c, d }; AddPolyline(points, 4, color, GuiDrawFlags_Closed, thickness); }
};

// A section of the user's layout file, "[type][name]" with one line per setting.
struct GuiSettingsSection
{
    std::string type, name;
    std::function<void()> clear;                    // before the file is read
    std::function<void(const char* line)> read;
    std::function<void(std::string& text)> write;   // appends lines
};

// What a UI package implements. Gui:: below forwards to the running one.
// One value of a theme: a colour (x, y, z, w: red, green, blue, opacity) or a size in x, between minimum and maximum.
struct GuiThemeValue
{
    std::string name, group;
    bool isColor = false;
    GuiVec4 value;
    float minimum = 0.f, maximum = 0.f;
};

class IGuiBackend
{
public:
    virtual ~IGuiBackend() = default;

    // ---- Windows, popups, regions ----
    virtual bool Begin(const char* name, bool* open, GuiWindowFlags flags) = 0;
    virtual void End() = 0;
    virtual bool BeginChild(const char* id, const GuiVec2& size, GuiChildFlags childFlags, GuiWindowFlags flags) = 0;
    virtual void EndChild() = 0;
    virtual void SetNextWindowPos(const GuiVec2& position, GuiCond condition, const GuiVec2& pivot) = 0;
    virtual void SetNextWindowSize(const GuiVec2& size, GuiCond condition) = 0;
    virtual void SetNextWindowSizeConstraints(const GuiVec2& minimum, const GuiVec2& maximum) = 0;
    virtual bool IsWindowAppearing() = 0;
    virtual bool IsWindowFocused(GuiFocusedFlags flags) = 0;
    virtual bool IsWindowHovered(GuiHoveredFlags flags) = 0;
    virtual GuiVec2 GetWindowPos() = 0;
    virtual GuiVec2 GetWindowSize() = 0;
    virtual void SetNextWindowBgAlpha(float alpha) = 0;
    virtual void SetNextWindowScroll(const GuiVec2& scroll) = 0;
    virtual bool HasNextWindowSize() = 0;             // SetNextWindowSize was called for the next Begin
    virtual const char* GetWindowTitle() = 0;
    // By title, from this session or the user's layout file. False: never seen.
    virtual bool FindWindow(const char* title, GuiWindowInfo& window) = 0;
    virtual void SetWindowFocus(const char* title) = 0;   // null: no window
    virtual bool IsWindowFocused(const char* title) = 0;  // or a child of it
    virtual bool IsAnyWindowFocused() = 0;
    // Fills what the menu bar and the toolbar leave of the main window; builds the default layout when none was saved.
    virtual void DockSpace() = 0;
    // An EditorPanelDockArea, for a window that has no saved place.
    virtual void DockWindowToArea(const char* title, int area) = 0;
    // Across the main window, below the menu bar. Ends with End.
    virtual bool BeginToolbar(const char* id, float height, GuiWindowFlags flags) = 0;
    virtual bool BeginMainMenuBar() = 0;
    virtual void EndMainMenuBar() = 0;
    virtual bool BeginPopupContextWindow(const char* id, GuiPopupFlags flags) = 0;
    virtual void OpenPopupOnItemClick(const char* id, GuiPopupFlags flags) = 0;
    virtual void OpenPopup(const char* id, GuiPopupFlags flags) = 0;
    virtual bool BeginPopup(const char* id, GuiWindowFlags flags) = 0;
    virtual bool BeginPopupModal(const char* name, bool* open, GuiWindowFlags flags) = 0;
    virtual bool BeginPopupContextItem(const char* id, GuiPopupFlags flags) = 0;
    virtual void EndPopup() = 0;
    virtual void CloseCurrentPopup() = 0;
    virtual bool IsPopupOpen(const char* id, GuiPopupFlags flags) = 0;
    virtual bool BeginMenu(const char* label, bool enabled) = 0;
    virtual void EndMenu() = 0;
    virtual bool MenuItem(const char* label, const char* shortcut, bool selected, bool enabled) = 0;
    virtual bool BeginTooltip() = 0;
    virtual void EndTooltip() = 0;
    virtual void SetTooltip(const char* text) = 0;
    virtual void SetItemTooltip(const char* text) = 0;

    // ---- Layout ----
    virtual void SameLine(float offset, float spacing) = 0;
    virtual void Separator() = 0;
    virtual void SeparatorText(const char* label) = 0;
    virtual void Spacing() = 0;
    virtual void Dummy(const GuiVec2& size) = 0;
    virtual void BeginGroup() = 0;
    virtual void EndGroup() = 0;
    virtual void AlignTextToFramePadding() = 0;
    virtual void SetNextItemWidth(float width) = 0;
    virtual void PushItemWidth(float width) = 0;
    virtual void PopItemWidth() = 0;
    virtual GuiVec2 GetCursorPos() = 0;
    virtual void SetCursorPos(const GuiVec2& position) = 0;
    virtual GuiVec2 GetCursorScreenPos() = 0;
    virtual void SetCursorScreenPos(const GuiVec2& position) = 0;
    virtual GuiVec2 GetContentRegionAvail() = 0;
    virtual GuiVec2 GetWindowContentRegionMax() = 0;
    virtual float GetFrameHeight() = 0;
    virtual float GetFrameHeightWithSpacing() = 0;
    virtual float GetScrollX() = 0;
    virtual void SetScrollX(float scroll) = 0;
    virtual void SetScrollHereY(float ratio) = 0;
    virtual void Indent(float width) = 0;
    virtual void Unindent(float width) = 0;
    virtual void PushTextWrapPos(float x) = 0;           // 0: the right edge of the region
    virtual void PopTextWrapPos() = 0;
    virtual bool IsRectVisible(const GuiVec2& size) = 0;  // at the cursor
    virtual float GetTextLineHeight() = 0;
    virtual void PushClipRect(const GuiVec2& minimum, const GuiVec2& maximum, bool intersect) = 0;
    virtual void PopClipRect() = 0;

    // ---- Identity and state ----
    virtual void PushID(const char* id) = 0;
    virtual void PushID(const void* id) = 0;
    virtual void PushID(int id) = 0;
    virtual void PopID() = 0;
    virtual GuiID GetID(const char* id) = 0;
    virtual void BeginDisabled(bool disabled) = 0;
    virtual void EndDisabled() = 0;
    virtual void SetNextItemOpen(bool open, GuiCond condition) = 0;
    // Opens or closes a tree node or header of the current window by its label, drawn or not.
    virtual void SetItemOpen(const char* label, bool open) = 0;
    // A number kept for an ID while the program runs; 0 at first.
    virtual int GetStateInt(GuiID id) = 0;
    virtual void SetStateInt(GuiID id, int value) = 0;
    // Checkboxes show a dash: the selected objects differ.
    virtual void PushMixedValue() = 0;
    virtual void PopMixedValue() = 0;
    virtual void SetNextItemAllowOverlap() = 0;
    virtual void SetKeyboardFocusHere(int offset) = 0;
    virtual void PushStyleColor(GuiCol index, const GuiVec4& color) = 0;
    virtual void PopStyleColor(int count) = 0;
    virtual void PushStyleVar(GuiStyleVar index, float value) = 0;
    virtual void PushStyleVar(GuiStyleVar index, const GuiVec2& value) = 0;
    virtual void PopStyleVar(int count) = 0;

    // ---- Widgets ----
    enum class TextKind { Normal, Disabled, Wrapped, Colored };
    virtual void Text(TextKind kind, const GuiVec4& color, const char* begin, const char* end) = 0;
    virtual bool Button(const char* label, const GuiVec2& size) = 0;
    virtual bool SmallButton(const char* label) = 0;
    virtual bool InvisibleButton(const char* id, const GuiVec2& size, GuiButtonFlags flags) = 0;
    virtual bool ColorButton(const char* id, const GuiVec4& color, GuiColorEditFlags flags, const GuiVec2& size) = 0;
    virtual bool Checkbox(const char* label, bool* value) = 0;
    virtual bool RadioButton(const char* label, bool active) = 0;
    virtual bool Selectable(const char* label, bool selected, GuiSelectableFlags flags, const GuiVec2& size) = 0;
    virtual bool BeginCombo(const char* label, const char* preview, GuiComboFlags flags) = 0;
    virtual void EndCombo() = 0;
    virtual bool Combo(const char* label, int* current, const char* const* items, int count, int maximumHeight) = 0;
    // Float and Double, one to four of them. Limits null: none.
    virtual bool DragScalar(const char* label, GuiDataType type, void* values, int components, float speed,
        const void* minimum, const void* maximum, const char* format, GuiSliderFlags flags) = 0;
    virtual bool DragFloatRange2(const char* label, float* low, float* high, float speed, float minimum, float maximum,
        const char* format, const char* formatHigh, GuiSliderFlags flags) = 0;
    virtual bool SliderScalar(const char* label, GuiDataType type, void* value, const void* minimum, const void* maximum,
        const char* format, GuiSliderFlags flags) = 0;
    virtual bool InputScalar(const char* label, GuiDataType type, void* value, const void* step, const void* stepFast,
        const char* format, GuiInputTextFlags flags) = 0;
    virtual bool InputText(const char* label, const char* hint, char* buffer, size_t size, GuiInputTextFlags flags) = 0;
    virtual bool ColorEdit(const char* label, float* color, bool alpha, GuiColorEditFlags flags) = 0;
    virtual bool TreeNode(const char* label, GuiTreeNodeFlags flags) = 0;
    virtual bool TreeNode(const void* id, const char* label, GuiTreeNodeFlags flags) = 0;
    virtual void TreePush(const char* id) = 0;
    virtual bool ArrowButton(const char* id, GuiDir direction) = 0;
    virtual void LabelText(const char* label, const char* text) = 0;
    // Text of many lines that can be selected and copied but not changed.
    virtual void TextBlock(const char* label, const char* text, const GuiVec2& size, bool scrollToBottom) = 0;
    virtual void TreePop() = 0;
    virtual bool CollapsingHeader(const char* label, GuiTreeNodeFlags flags) = 0;
    virtual void ProgressBar(float fraction, const GuiVec2& size, const char* overlay) = 0;
    virtual void Image(GuiTextureID texture, const GuiVec2& size, const GuiVec2& uv0, const GuiVec2& uv1) = 0;
    virtual bool BeginTabBar(const char* id, GuiTabBarFlags flags) = 0;
    virtual void EndTabBar() = 0;
    virtual bool BeginTabItem(const char* label, bool* open, GuiTabItemFlags flags) = 0;
    virtual void EndTabItem() = 0;
    virtual bool BeginTable(const char* id, int columns, GuiTableFlags flags, const GuiVec2& size) = 0;
    virtual void EndTable() = 0;
    virtual void TableSetupColumn(const char* label, GuiTableColumnFlags flags, float width) = 0;
    virtual void TableHeadersRow() = 0;
    virtual void TableNextRow() = 0;
    virtual bool TableNextColumn() = 0;
    virtual bool BeginDragDropSource(GuiDragDropFlags flags) = 0;
    virtual void SetDragDropPayload(const char* type, const void* data, size_t size) = 0;
    virtual void EndDragDropSource() = 0;
    // The whole window as a target; ends with EndDragDropTarget.
    virtual bool BeginWindowDropTarget(const char* id) = 0;
    virtual bool BeginDragDropTarget() = 0;
    virtual const GuiPayload* AcceptDragDropPayload(const char* type, GuiDragDropFlags flags) = 0;
    virtual void EndDragDropTarget() = 0;

    // ---- The last item ----
    virtual GuiID GetItemID() = 0;
    virtual bool IsItemVisible() = 0;
    virtual bool IsItemToggledOpen() = 0;
    virtual bool IsAnyItemHovered() = 0;
    // For IUiAutomation: the name of an item that draws its own text, its tooltip, and an area that tests the mouse itself.
    virtual void NameItem(const char* label) = 0;
    virtual void DescribeItem(const char* tooltip) = 0;
    virtual void NameRegion(const char* label, const GuiVec2& minimum, const GuiVec2& maximum) = 0;
    virtual bool IsItemHovered(GuiHoveredFlags flags) = 0;
    virtual bool IsItemActive() = 0;
    virtual bool IsItemActivated() = 0;
    virtual bool IsItemClicked(GuiMouseButton button) = 0;
    virtual bool IsItemDeactivated() = 0;
    virtual bool IsItemDeactivatedAfterEdit() = 0;
    virtual GuiVec2 GetItemRectMin() = 0;
    virtual GuiVec2 GetItemRectMax() = 0;

    // ---- Input ----
    virtual bool IsAnyItemActive() = 0;
    virtual bool IsKeyDown(GuiKey key) = 0;
    virtual bool IsKeyPressed(GuiKey key, bool repeat) = 0;
    virtual const char* GetKeyName(GuiKey key) = 0;
    virtual bool IsMouseDown(GuiMouseButton button) = 0;
    virtual bool IsMouseClicked(GuiMouseButton button, bool repeat) = 0;
    virtual bool IsMouseDoubleClicked(GuiMouseButton button) = 0;
    virtual bool IsMouseDragging(GuiMouseButton button, float threshold) = 0;
    virtual bool IsMouseReleased(GuiMouseButton button) = 0;
    virtual void SetClipboardText(const char* text) = 0;
    virtual bool IsMouseHoveringRect(const GuiVec2& minimum, const GuiVec2& maximum, bool clip) = 0;
    virtual void SetMouseCursor(GuiMouseCursor cursor) = 0;

    // ---- Drawing, style, frame ----
    virtual GuiDrawList* GetWindowDrawList() = 0;
    virtual GuiDrawList* GetForegroundDrawList() = 0;
    virtual GuiVec4 GetStyleColor(GuiCol index) = 0;
    virtual float GetAlpha() = 0;                   // of a disabled block; 1 otherwise
    virtual const GuiIO& GetIO() = 0;
    virtual const GuiStyle& GetStyle() = 0;
    virtual const GuiViewport* GetMainViewport() = 0;
    virtual double GetTime() = 0;
    virtual int GetFrameCount() = 0;
    virtual float GetFontSize() = 0;
    // Pixels for one unit of a design made at 100 %: display scaling times the user's own size.
    virtual float Scale() { return 1.f; }
    virtual bool FontHasGlyph(GuiWchar codepoint) = 0;
    // size 0: the current one.
    virtual GuiVec2 CalcTextSize(const char* begin, const char* end, bool hideAfterHashes, float wrapWidth, float size) = 0;

    // ---- The user's layout file, themes ----
    virtual void AddSettings(GuiSettingsSection section) = 0;
    virtual void SaveSettings() = 0;                 // now, rather than soon after MarkSettingsDirty
    virtual void MarkSettingsDirty() = 0;
    virtual bool RefreshThemes(std::string* message) = 0;
    virtual const std::vector<std::string>& Themes() = 0;
    virtual bool ApplyTheme(const std::string& name, std::string* error) = 0;
    virtual std::string ThemeDirectory() = 0;       // empty: the themes are built in
    // The theme in use, value by value, for a UI whose themes can be edited; empty for others. Changes show at once and
    // last until another theme is applied or SaveTheme writes them.
    virtual std::vector<GuiThemeValue> ThemeValues() { return {}; }
    virtual bool SetThemeValue(const std::string&, const GuiVec4&) { return false; }
    virtual bool IsThemeEdited() { return false; }
    virtual bool SaveTheme(const std::string&, std::string* error) { if (error) *error = "The themes of this UI are edited in their files."; return false; }
    virtual bool DeleteTheme(const std::string&, std::string* error) { if (error) *error = "The themes of this UI are edited in their files."; return false; }
};

namespace Gui
{
// Set by the running UI package while it is initialized. Every other call needs one.
void SetBackend(IGuiBackend* backend);
bool IsAvailable();
IGuiBackend& Backend();

// ---- Windows, popups, regions ----
inline bool Begin(const char* name, bool* open = nullptr, GuiWindowFlags flags = 0) { return Backend().Begin(name, open, flags); }
inline void End() { Backend().End(); }
inline bool BeginChild(const char* id, const GuiVec2& size = {}, GuiChildFlags childFlags = 0, GuiWindowFlags flags = 0)
{ return Backend().BeginChild(id, size, childFlags, flags); }
inline void EndChild() { Backend().EndChild(); }
inline void SetNextWindowPos(const GuiVec2& position, GuiCond condition = 0, const GuiVec2& pivot = {})
{ Backend().SetNextWindowPos(position, condition, pivot); }
inline void SetNextWindowSize(const GuiVec2& size, GuiCond condition = 0) { Backend().SetNextWindowSize(size, condition); }
inline void SetNextWindowSizeConstraints(const GuiVec2& minimum, const GuiVec2& maximum)
{ Backend().SetNextWindowSizeConstraints(minimum, maximum); }
inline bool IsWindowAppearing() { return Backend().IsWindowAppearing(); }
inline bool IsWindowFocused(GuiFocusedFlags flags = 0) { return Backend().IsWindowFocused(flags); }
inline bool IsWindowHovered(GuiHoveredFlags flags = 0) { return Backend().IsWindowHovered(flags); }
inline GuiVec2 GetWindowPos() { return Backend().GetWindowPos(); }
inline GuiVec2 GetWindowSize() { return Backend().GetWindowSize(); }
inline float GetWindowWidth() { return Backend().GetWindowSize().x; }
inline float GetWindowHeight() { return Backend().GetWindowSize().y; }
inline void SetNextWindowBgAlpha(float alpha) { Backend().SetNextWindowBgAlpha(alpha); }
inline void SetNextWindowScroll(const GuiVec2& scroll) { Backend().SetNextWindowScroll(scroll); }
inline bool HasNextWindowSize() { return Backend().HasNextWindowSize(); }
inline const char* GetWindowTitle() { return Backend().GetWindowTitle(); }
inline bool FindWindow(const char* title, GuiWindowInfo& window) { return Backend().FindWindow(title, window); }
inline bool IsWindowKnown(const char* title) { GuiWindowInfo window; return Backend().FindWindow(title, window) && window.saved; }
inline void SetWindowFocus(const char* title) { Backend().SetWindowFocus(title); }
inline bool IsWindowFocused(const char* title) { return Backend().IsWindowFocused(title); }
inline bool IsAnyWindowFocused() { return Backend().IsAnyWindowFocused(); }
inline void DockSpace() { Backend().DockSpace(); }
inline void DockWindowToArea(const char* title, int area) { Backend().DockWindowToArea(title, area); }
inline bool BeginToolbar(const char* id, float height, GuiWindowFlags flags) { return Backend().BeginToolbar(id, height, flags); }
inline bool BeginMainMenuBar() { return Backend().BeginMainMenuBar(); }
inline void EndMainMenuBar() { Backend().EndMainMenuBar(); }
inline bool BeginPopupContextWindow(const char* id, GuiPopupFlags flags) { return Backend().BeginPopupContextWindow(id, flags); }
inline void OpenPopupOnItemClick(const char* id, GuiPopupFlags flags) { Backend().OpenPopupOnItemClick(id, flags); }
inline void OpenPopup(const char* id, GuiPopupFlags flags = 0) { Backend().OpenPopup(id, flags); }
inline bool BeginPopup(const char* id, GuiWindowFlags flags = 0) { return Backend().BeginPopup(id, flags); }
inline bool BeginPopupModal(const char* name, bool* open = nullptr, GuiWindowFlags flags = 0)
{ return Backend().BeginPopupModal(name, open, flags); }
inline bool BeginPopupContextItem(const char* id = nullptr, GuiPopupFlags flags = 0)
{ return Backend().BeginPopupContextItem(id, flags); }
inline void EndPopup() { Backend().EndPopup(); }
inline void CloseCurrentPopup() { Backend().CloseCurrentPopup(); }
inline bool IsPopupOpen(const char* id, GuiPopupFlags flags = 0) { return Backend().IsPopupOpen(id, flags); }
inline bool BeginMenu(const char* label, bool enabled = true) { return Backend().BeginMenu(label, enabled); }
inline void EndMenu() { Backend().EndMenu(); }
inline bool MenuItem(const char* label, const char* shortcut = nullptr, bool selected = false, bool enabled = true)
{ return Backend().MenuItem(label, shortcut, selected, enabled); }
inline bool MenuItem(const char* label, const char* shortcut, bool* selected, bool enabled = true)
{
    const bool clicked = Backend().MenuItem(label, shortcut, selected && *selected, enabled);
    if (clicked && selected) *selected = !*selected;
    return clicked;
}
inline bool BeginTooltip() { return Backend().BeginTooltip(); }
inline void EndTooltip() { Backend().EndTooltip(); }
void SetTooltip(const char* format, ...) GUI_FORMAT(1);
void SetItemTooltip(const char* format, ...) GUI_FORMAT(1);

// ---- Layout ----
inline void SameLine(float offset = 0.f, float spacing = -1.f) { Backend().SameLine(offset, spacing); }
inline void Separator() { Backend().Separator(); }
inline void SeparatorText(const char* label) { Backend().SeparatorText(label); }
inline void Spacing() { Backend().Spacing(); }
inline void Dummy(const GuiVec2& size) { Backend().Dummy(size); }
inline void BeginGroup() { Backend().BeginGroup(); }
inline void EndGroup() { Backend().EndGroup(); }
inline void AlignTextToFramePadding() { Backend().AlignTextToFramePadding(); }
inline float Scale() { return Backend().Scale(); }
// A fixed size as it is at 100 %, for the present scale. Sizes from the font or from the space left are scaled already.
inline float Px(float size) { return size * Scale(); }
inline GuiVec2 Px(GuiVec2 size) { return { size.x * Scale(), size.y * Scale() }; }
inline void SetNextItemWidth(float width) { Backend().SetNextItemWidth(width); }
inline void PushItemWidth(float width) { Backend().PushItemWidth(width); }
inline void PopItemWidth() { Backend().PopItemWidth(); }
inline GuiVec2 GetCursorPos() { return Backend().GetCursorPos(); }
inline float GetCursorPosX() { return Backend().GetCursorPos().x; }
inline float GetCursorPosY() { return Backend().GetCursorPos().y; }
inline void SetCursorPos(const GuiVec2& position) { Backend().SetCursorPos(position); }
inline GuiVec2 GetCursorScreenPos() { return Backend().GetCursorScreenPos(); }
inline void SetCursorScreenPos(const GuiVec2& position) { Backend().SetCursorScreenPos(position); }
inline GuiVec2 GetContentRegionAvail() { return Backend().GetContentRegionAvail(); }
inline GuiVec2 GetWindowContentRegionMax() { return Backend().GetWindowContentRegionMax(); }
inline float GetFrameHeight() { return Backend().GetFrameHeight(); }
inline float GetFrameHeightWithSpacing() { return Backend().GetFrameHeightWithSpacing(); }
inline float GetScrollX() { return Backend().GetScrollX(); }
inline void SetScrollX(float scroll) { Backend().SetScrollX(scroll); }
inline void SetScrollHereY(float ratio = .5f) { Backend().SetScrollHereY(ratio); }
inline void Indent(float width = 0.f) { Backend().Indent(width); }
inline void Unindent(float width = 0.f) { Backend().Unindent(width); }
inline void PushTextWrapPos(float x = 0.f) { Backend().PushTextWrapPos(x); }
inline void PopTextWrapPos() { Backend().PopTextWrapPos(); }
inline bool IsRectVisible(const GuiVec2& size) { return Backend().IsRectVisible(size); }
inline float GetTextLineHeight() { return Backend().GetTextLineHeight(); }
inline void SetCursorPosX(float x) { Backend().SetCursorPos({ x, Backend().GetCursorPos().y }); }
inline void PushClipRect(const GuiVec2& minimum, const GuiVec2& maximum, bool intersect)
{ Backend().PushClipRect(minimum, maximum, intersect); }
inline void PopClipRect() { Backend().PopClipRect(); }

// ---- Identity and state ----
inline void PushID(const char* id) { Backend().PushID(id); }
inline void PushID(const void* id) { Backend().PushID(id); }
inline void PushID(int id) { Backend().PushID(id); }
inline void PopID() { Backend().PopID(); }
inline GuiID GetID(const char* id) { return Backend().GetID(id); }
inline void BeginDisabled(bool disabled = true) { Backend().BeginDisabled(disabled); }
inline void EndDisabled() { Backend().EndDisabled(); }
inline void SetNextItemOpen(bool open, GuiCond condition = 0) { Backend().SetNextItemOpen(open, condition); }
inline void SetItemOpen(const char* label, bool open) { Backend().SetItemOpen(label, open); }
inline int GetStateInt(GuiID id) { return Backend().GetStateInt(id); }
inline void SetStateInt(GuiID id, int value) { Backend().SetStateInt(id, value); }
inline void PushMixedValue() { Backend().PushMixedValue(); }
inline void PopMixedValue() { Backend().PopMixedValue(); }
inline void SetNextItemAllowOverlap() { Backend().SetNextItemAllowOverlap(); }
inline void SetKeyboardFocusHere(int offset = 0) { Backend().SetKeyboardFocusHere(offset); }
inline float Lerp(float from, float to, float t) { return from + (to - from) * t; }
inline GuiVec4 Lerp(const GuiVec4& from, const GuiVec4& to, float t)
{ return { Lerp(from.x, to.x, t), Lerp(from.y, to.y, t), Lerp(from.z, to.z, t), Lerp(from.w, to.w, t) }; }
GuiVec4 ColorConvertU32ToFloat4(GuiU32 color);
GuiU32 ColorConvertFloat4ToU32(const GuiVec4& color);
void ColorConvertHSVtoRGB(float h, float s, float v, float& r, float& g, float& b);
inline void PushStyleColor(GuiCol index, const GuiVec4& color) { Backend().PushStyleColor(index, color); }
inline void PushStyleColor(GuiCol index, GuiU32 color) { Backend().PushStyleColor(index, ColorConvertU32ToFloat4(color)); }
inline void PopStyleColor(int count = 1) { Backend().PopStyleColor(count); }
inline void PushStyleVar(GuiStyleVar index, float value) { Backend().PushStyleVar(index, value); }
inline void PushStyleVar(GuiStyleVar index, const GuiVec2& value) { Backend().PushStyleVar(index, value); }
inline void PopStyleVar(int count = 1) { Backend().PopStyleVar(count); }

// ---- Widgets ----
inline void TextUnformatted(const char* begin, const char* end = nullptr)
{ Backend().Text(IGuiBackend::TextKind::Normal, {}, begin, end); }
void Text(const char* format, ...) GUI_FORMAT(1);
void TextColored(const GuiVec4& color, const char* format, ...) GUI_FORMAT(2);
void TextDisabled(const char* format, ...) GUI_FORMAT(1);
void TextWrapped(const char* format, ...) GUI_FORMAT(1);
inline bool Button(const char* label, const GuiVec2& size = {}) { return Backend().Button(label, size); }
inline bool SmallButton(const char* label) { return Backend().SmallButton(label); }
inline bool InvisibleButton(const char* id, const GuiVec2& size, GuiButtonFlags flags = 0)
{ return Backend().InvisibleButton(id, size, flags); }
inline bool ColorButton(const char* id, const GuiVec4& color, GuiColorEditFlags flags = 0, const GuiVec2& size = {})
{ return Backend().ColorButton(id, color, flags, size); }
inline bool Checkbox(const char* label, bool* value) { return Backend().Checkbox(label, value); }
inline bool RadioButton(const char* label, bool active) { return Backend().RadioButton(label, active); }
inline bool RadioButton(const char* label, int* value, int button)
{
    const bool pressed = Backend().RadioButton(label, *value == button);
    if (pressed) *value = button;
    return pressed;
}
inline bool Selectable(const char* label, bool selected = false, GuiSelectableFlags flags = 0, const GuiVec2& size = {})
{ return Backend().Selectable(label, selected, flags, size); }
inline bool Selectable(const char* label, bool* selected, GuiSelectableFlags flags = 0, const GuiVec2& size = {})
{
    const bool pressed = Backend().Selectable(label, *selected, flags, size);
    if (pressed) *selected = !*selected;
    return pressed;
}
inline bool BeginCombo(const char* label, const char* preview, GuiComboFlags flags = 0)
{ return Backend().BeginCombo(label, preview, flags); }
inline void EndCombo() { Backend().EndCombo(); }
inline bool Combo(const char* label, int* current, const char* const items[], int count, int maximumHeight = -1)
{ return Backend().Combo(label, current, items, count, maximumHeight); }
// Items after each other, each ended by a zero, with one more zero at the end.
bool Combo(const char* label, int* current, const char* itemsSeparatedByZeros, int maximumHeight = -1);
inline bool DragScalarN(const char* label, GuiDataType type, void* values, int components, float speed = 1.f,
    const void* minimum = nullptr, const void* maximum = nullptr, const char* format = nullptr, GuiSliderFlags flags = 0)
{ return Backend().DragScalar(label, type, values, components, speed, minimum, maximum, format, flags); }
inline bool DragScalar(const char* label, GuiDataType type, void* value, float speed = 1.f, const void* minimum = nullptr,
    const void* maximum = nullptr, const char* format = nullptr, GuiSliderFlags flags = 0)
{ return Backend().DragScalar(label, type, value, 1, speed, minimum, maximum, format, flags); }
inline bool DragFloat(const char* label, float* value, float speed = 1.f, float minimum = 0.f, float maximum = 0.f,
    const char* format = "%.3f", GuiSliderFlags flags = 0)
{ return Backend().DragScalar(label, GuiDataType_Float, value, 1, speed, &minimum, &maximum, format, flags); }
inline bool DragFloat3(const char* label, float values[3], float speed = 1.f, float minimum = 0.f, float maximum = 0.f,
    const char* format = "%.3f", GuiSliderFlags flags = 0)
{ return Backend().DragScalar(label, GuiDataType_Float, values, 3, speed, &minimum, &maximum, format, flags); }
inline bool DragFloatRange2(const char* label, float* low, float* high, float speed = 1.f, float minimum = 0.f,
    float maximum = 0.f, const char* format = "%.3f", const char* formatHigh = nullptr, GuiSliderFlags flags = 0)
{ return Backend().DragFloatRange2(label, low, high, speed, minimum, maximum, format, formatHigh, flags); }
inline bool DragFloat4(const char* label, float values[4], float speed = 1.f, float minimum = 0.f, float maximum = 0.f,
    const char* format = "%.3f", GuiSliderFlags flags = 0)
{ return Backend().DragScalar(label, GuiDataType_Float, values, 4, speed, &minimum, &maximum, format, flags); }
inline bool DragInt(const char* label, int* value, float speed = 1.f, int minimum = 0, int maximum = 0,
    const char* format = "%d", GuiSliderFlags flags = 0)
{ return Backend().DragScalar(label, GuiDataType_S32, value, 1, speed, &minimum, &maximum, format, flags); }
inline bool SliderFloat(const char* label, float* value, float minimum, float maximum, const char* format = "%.3f",
    GuiSliderFlags flags = 0)
{ return Backend().SliderScalar(label, GuiDataType_Float, value, &minimum, &maximum, format, flags); }
inline bool SliderInt(const char* label, int* value, int minimum, int maximum, const char* format = "%d",
    GuiSliderFlags flags = 0)
{ return Backend().SliderScalar(label, GuiDataType_S32, value, &minimum, &maximum, format, flags); }
inline bool InputFloat(const char* label, float* value, float step = 0.f, float stepFast = 0.f, const char* format = "%.3f",
    GuiInputTextFlags flags = 0)
{
    return Backend().InputScalar(label, GuiDataType_Float, value, step > 0.f ? &step : nullptr,
        stepFast > 0.f ? &stepFast : nullptr, format, flags);
}
inline bool InputUInt(const char* label, uint32_t* value, GuiInputTextFlags flags = 0)
{ return Backend().InputScalar(label, GuiDataType_U32, value, nullptr, nullptr, nullptr, flags); }
inline bool InputInt(const char* label, int* value, int step = 1, int stepFast = 100, GuiInputTextFlags flags = 0)
{
    return Backend().InputScalar(label, GuiDataType_S32, value, step > 0 ? &step : nullptr, stepFast > 0 ? &stepFast : nullptr,
        "%d", flags);
}
inline bool InputText(const char* label, char* buffer, size_t size, GuiInputTextFlags flags = 0)
{ return Backend().InputText(label, nullptr, buffer, size, flags); }
inline bool InputTextWithHint(const char* label, const char* hint, char* buffer, size_t size, GuiInputTextFlags flags = 0)
{ return Backend().InputText(label, hint, buffer, size, flags); }
inline bool ColorEdit3(const char* label, float color[3], GuiColorEditFlags flags = 0)
{ return Backend().ColorEdit(label, color, false, flags); }
inline bool ColorEdit4(const char* label, float color[4], GuiColorEditFlags flags = 0)
{ return Backend().ColorEdit(label, color, true, flags); }
inline bool TreeNode(const char* label) { return Backend().TreeNode(label, 0); }
inline bool TreeNodeEx(const char* label, GuiTreeNodeFlags flags = 0) { return Backend().TreeNode(label, flags); }
inline bool TreeNodeEx(const void* id, GuiTreeNodeFlags flags, const char* label) { return Backend().TreeNode(id, label, flags); }
inline void TreePush(const char* id) { Backend().TreePush(id); }
inline bool ArrowButton(const char* id, GuiDir direction) { return Backend().ArrowButton(id, direction); }
inline void LabelText(const char* label, const char* text) { Backend().LabelText(label, text); }
inline void TextBlock(const char* label, const char* text, const GuiVec2& size, bool scrollToBottom = false)
{ Backend().TextBlock(label, text, size, scrollToBottom); }
inline void TreePop() { Backend().TreePop(); }
inline bool CollapsingHeader(const char* label, GuiTreeNodeFlags flags = 0) { return Backend().CollapsingHeader(label, flags); }
inline void ProgressBar(float fraction, const GuiVec2& size = { -1.175494351e-38f, 0.f }, const char* overlay = nullptr)
{ Backend().ProgressBar(fraction, size, overlay); }
inline void Image(GuiTextureID texture, const GuiVec2& size, const GuiVec2& uv0 = {}, const GuiVec2& uv1 = { 1.f, 1.f })
{ Backend().Image(texture, size, uv0, uv1); }
inline bool BeginTabBar(const char* id, GuiTabBarFlags flags = 0) { return Backend().BeginTabBar(id, flags); }
inline void EndTabBar() { Backend().EndTabBar(); }
inline bool BeginTabItem(const char* label, bool* open = nullptr, GuiTabItemFlags flags = 0)
{ return Backend().BeginTabItem(label, open, flags); }
inline void EndTabItem() { Backend().EndTabItem(); }
inline bool BeginTable(const char* id, int columns, GuiTableFlags flags = 0, const GuiVec2& size = {})
{ return Backend().BeginTable(id, columns, flags, size); }
inline void EndTable() { Backend().EndTable(); }
inline void TableSetupColumn(const char* label, GuiTableColumnFlags flags = 0, float width = 0.f)
{ Backend().TableSetupColumn(label, flags, width); }
inline void TableHeadersRow() { Backend().TableHeadersRow(); }
inline void TableNextRow() { Backend().TableNextRow(); }
inline bool TableNextColumn() { return Backend().TableNextColumn(); }
inline bool BeginDragDropSource(GuiDragDropFlags flags = 0) { return Backend().BeginDragDropSource(flags); }
inline void SetDragDropPayload(const char* type, const void* data, size_t size) { Backend().SetDragDropPayload(type, data, size); }
inline void EndDragDropSource() { Backend().EndDragDropSource(); }
inline bool BeginWindowDropTarget(const char* id) { return Backend().BeginWindowDropTarget(id); }
inline bool BeginDragDropTarget() { return Backend().BeginDragDropTarget(); }
inline const GuiPayload* AcceptDragDropPayload(const char* type, GuiDragDropFlags flags = 0)
{ return Backend().AcceptDragDropPayload(type, flags); }
inline void EndDragDropTarget() { Backend().EndDragDropTarget(); }

// ---- The last item ----
inline GuiID GetItemID() { return Backend().GetItemID(); }
inline bool IsItemVisible() { return Backend().IsItemVisible(); }
inline bool IsItemToggledOpen() { return Backend().IsItemToggledOpen(); }
inline bool IsAnyItemHovered() { return Backend().IsAnyItemHovered(); }
inline void NameItem(const char* label) { Backend().NameItem(label); }
inline void DescribeItem(const char* tooltip) { Backend().DescribeItem(tooltip); }
inline void NameRegion(const char* label, const GuiVec2& minimum, const GuiVec2& maximum)
{ Backend().NameRegion(label, minimum, maximum); }
inline bool IsItemHovered(GuiHoveredFlags flags = 0) { return Backend().IsItemHovered(flags); }
inline bool IsItemActive() { return Backend().IsItemActive(); }
inline bool IsItemActivated() { return Backend().IsItemActivated(); }
inline bool IsItemClicked(GuiMouseButton button = 0) { return Backend().IsItemClicked(button); }
inline bool IsItemDeactivated() { return Backend().IsItemDeactivated(); }
inline bool IsItemDeactivatedAfterEdit() { return Backend().IsItemDeactivatedAfterEdit(); }
inline GuiVec2 GetItemRectMin() { return Backend().GetItemRectMin(); }
inline GuiVec2 GetItemRectMax() { return Backend().GetItemRectMax(); }

// ---- Input ----
inline bool IsAnyItemActive() { return Backend().IsAnyItemActive(); }
inline bool IsKeyDown(GuiKey key) { return Backend().IsKeyDown(key); }
inline bool IsKeyPressed(GuiKey key, bool repeat = true) { return Backend().IsKeyPressed(key, repeat); }
inline const char* GetKeyName(GuiKey key) { return Backend().GetKeyName(key); }
inline bool IsMouseDown(GuiMouseButton button) { return Backend().IsMouseDown(button); }
inline bool IsMouseClicked(GuiMouseButton button, bool repeat = false) { return Backend().IsMouseClicked(button, repeat); }
inline bool IsMouseDoubleClicked(GuiMouseButton button) { return Backend().IsMouseDoubleClicked(button); }
inline bool IsMouseDragging(GuiMouseButton button, float threshold = -1.f) { return Backend().IsMouseDragging(button, threshold); }
inline bool IsMouseReleased(GuiMouseButton button) { return Backend().IsMouseReleased(button); }
inline void SetClipboardText(const char* text) { Backend().SetClipboardText(text); }
inline bool IsMouseHoveringRect(const GuiVec2& minimum, const GuiVec2& maximum, bool clip = true)
{ return Backend().IsMouseHoveringRect(minimum, maximum, clip); }
inline void SetMouseCursor(GuiMouseCursor cursor) { Backend().SetMouseCursor(cursor); }

// ---- Drawing, style, frame ----
inline GuiDrawList* GetWindowDrawList() { return Backend().GetWindowDrawList(); }
inline GuiDrawList* GetForegroundDrawList() { return Backend().GetForegroundDrawList(); }
inline GuiVec4 GetStyleColorVec4(GuiCol index) { return Backend().GetStyleColor(index); }
// With the fade of a disabled block, unlike GetStyleColorVec4.
GuiU32 GetColorU32(GuiCol index, float alpha = 1.f);
GuiU32 GetColorU32(const GuiVec4& color);
inline const GuiIO& GetIO() { return Backend().GetIO(); }
inline const GuiStyle& GetStyle() { return Backend().GetStyle(); }
inline const GuiViewport* GetMainViewport() { return Backend().GetMainViewport(); }
inline double GetTime() { return Backend().GetTime(); }
inline int GetFrameCount() { return Backend().GetFrameCount(); }
inline float GetFontSize() { return Backend().GetFontSize(); }
const GuiFont* GetFont();
inline GuiVec2 CalcTextSize(const char* begin, const char* end = nullptr, bool hideAfterHashes = false, float wrapWidth = -1.f)
{ return Backend().CalcTextSize(begin, end, hideAfterHashes, wrapWidth, 0.f); }

// ---- The user's layout file, themes ----
inline void AddSettings(GuiSettingsSection section) { Backend().AddSettings(std::move(section)); }
// Nothing happens before a package runs.
inline void SaveSettings() { Backend().SaveSettings(); }
inline void MarkSettingsDirty() { if (IsAvailable()) Backend().MarkSettingsDirty(); }
inline bool RefreshThemes(std::string* message = nullptr) { return Backend().RefreshThemes(message); }
inline const std::vector<std::string>& Themes() { return Backend().Themes(); }
inline bool ApplyTheme(const std::string& name, std::string* error = nullptr) { return Backend().ApplyTheme(name, error); }
inline std::string ThemeDirectory() { return Backend().ThemeDirectory(); }
inline std::vector<GuiThemeValue> ThemeValues() { return Backend().ThemeValues(); }
inline bool SetThemeValue(const std::string& name, const GuiVec4& value) { return Backend().SetThemeValue(name, value); }
inline bool IsThemeEdited() { return Backend().IsThemeEdited(); }
inline bool SaveTheme(const std::string& name, std::string* error = nullptr) { return Backend().SaveTheme(name, error); }
inline bool DeleteTheme(const std::string& name, std::string* error = nullptr) { return Backend().DeleteTheme(name, error); }
}
}
