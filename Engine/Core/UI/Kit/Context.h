#pragma once

#include "Core/UI/Kit/DrawList.h"
#include "Core/UI/Kit/FontAtlas.h"
#include "Core/UI/Kit/Theme.h"
#include "Core/UI/Gui/Gui.h"
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Engine::UiKit
{

inline Vec2 ToVec(const GuiVec2& value) { return { value.x, value.y }; }
inline GuiVec2 ToGui(Vec2 value) { return { value.x, value.y }; }
inline Color ToColor(GuiU32 color)
{
    constexpr float scale = 1.f / 255.f;
    return { static_cast<float>(color & 255u) * scale, static_cast<float>((color >> 8) & 255u) * scale,
        static_cast<float>((color >> 16) & 255u) * scale, static_cast<float>(color >> 24) * scale };
}

enum class WidgetKind : uint8_t { Text, Button, Checkbox, Radio, Field, Combo, Tree, Menu, MenuItem, Tab, Other };

// What was drawn, for programs that drive the UI by label (Context::StartRecording).
struct RecordedWidget
{
    WidgetKind kind = WidgetKind::Other;
    Id id = 0, window = 0, owner = 0;       // owner: the window or child region it is in
    std::vector<Id> path;
    std::string label, tooltip, value;
    Rect rect, clip;
    bool enabled = true, checked = false, open = false;
};

struct WindowInfo
{
    enum class Kind { Window, Popup, Menu, MenuBar, Tooltip, DockHost };
    std::string name;
    Kind kind = Kind::Window;
    Id id = 0, dock = 0;
    Rect rect;
    bool front = false, focused = false;
    Id surface = 0;                         // the Surface it is drawn on; 0: the main one
    Id host = 0;                            // the floating window with docked panels that it lies in; 0: the main dock space
};

// A window of the system beside the main one, for a floating window that does not fit into it, or that lies on another
// such window. The program makes it, keeps it in place and draws `lists` in it.
struct Surface
{
    enum class Kind { Window, Popup, Tooltip } kind = Kind::Window;
    Id id = 0;
    Rect rect;                              // in the main surface's pixels
    std::string title;
    std::vector<const DrawList*> lists;
};

enum class DockSide { Tab, Left, Right, Top, Bottom };

// The toolkit's immediate-mode UI: windows that dock and float, layout, popups, widgets, tables, text editing, drag and
// drop. It keeps what lasts from frame to frame by ID. Input goes in through the Add calls, shapes come out as
// draw lists; the program supplies the platform and the renderer. One thread at a time.
class Context final : public IGuiBackend
{
public:
    struct Frame
    {
        Vec2 size;                      // of the surface
        float deltaTime = 1.f / 60.f;
        void* nativeWindow = nullptr;
        // The program shows Surfaces: floating windows may leave the main surface. `screens` are the monitors without
        // their task bars and `moved` how far the main surface moved since the last frame, all in its pixels.
        bool windowsLeave = false;
        std::vector<Rect> screens;
        std::vector<float> scales;      // each screen's scaling as a factor of the main surface's; empty: all the same
        Vec2 moved;
    };

    explicit Context(FontAtlas& fonts);
    ~Context() override;
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;

    // ---- The program's side ----
    void AddMouseMove(Vec2 position);
    void AddMouseLeave();
    void AddMouseButton(int button, bool down);
    void AddMouseWheel(float horizontal, float vertical);
    void AddKey(GuiKey key, bool down);
    void AddText(uint32_t codepoint);
    void AddFocusLost();
    bool HasInput() const { return !m_events.empty(); }

    void BeginFrame(const Frame& frame);
    void EndFrame();
    // Back to front.
    const std::vector<const DrawList*>& DrawLists() const { return m_output; }
    const std::vector<Surface>& Surfaces() const { return m_surfaces; }
    GuiMouseCursor Cursor() const { return m_cursor; }
    // Something moves or blinks, or input waits: draw another frame without new input.
    bool NeedsFrame() const;
    bool WantsMouse() const { return m_hoveredWindow || m_activeId || !m_popups.empty(); }
    bool WantsText() const { return m_edit.id != 0; }
    Vec2 TextCaret() const { return m_edit.caret; }
    void ClearFocus();

    std::function<std::string()> readClipboard;
    std::function<void(const std::string&)> writeClipboard;
    // Called for changes that should not be lost, SaveSettings; the program writes SaveLayout to its file.
    std::function<void()> saveSettings;
    // The docking to start with, in the layout file's format, and the panels that mark an area of DockWindowToArea.
    std::string defaultLayout;
    std::array<std::vector<std::string>, 5> areaAnchors;

    void SetTheme(const Theme& theme, float scale = 1.f);
    const Theme& CurrentTheme() const { return m_theme; }
    const std::string& CurrentThemeName() const { return m_themeName; }
    void SetScale(float scale) { SetTheme(Theme(m_baseTheme), scale); }
    std::string themeFolder;            // of .uitheme files (ThemeFile.h); RefreshThemes reads it. Empty: only the built-in themes
    FontAtlas& Fonts() { return m_fonts; }

    // The layout file: windows, docking, and the sections of AddSettings.
    void LoadLayout(const std::string& text);
    std::string SaveLayout() const;
    void ResetLayout();
    bool ConsumeLayoutDirty();

    // ---- For automation, between frames ----
    void StartRecording() { m_recordNext = true; }
    const std::vector<RecordedWidget>& Recorded() const { return m_recorded; }
    std::vector<WindowInfo> Windows() const;        // back to front
    uint64_t RecordSerial() const { return m_recordSerial; }
    static Id Hash(std::string_view label, Id seed);
    static Id HashPointer(const void* pointer, Id seed);
    void ScrollTo(Id owner, const Rect& rect);
    bool ScrollBy(Id owner, float lines);
    void StartTyping(Id item) { m_typeRequest = item; m_wantFrame = true; }
    void StopTyping();
    Id TypingInto() const { return m_edit.id; }
    bool IsTypingNumber() const { return m_edit.id && m_edit.number; }
    void ClosePopups() { m_closeAllPopups = true; m_wantFrame = true; }
    std::string WindowUnderMouse() const;
    bool Dock(const std::string& window, const std::string& target, DockSide side, float ratio, std::string& error);
    void Undock(const std::string& window);
    void PlaceWindow(const std::string& window, Vec2 position, Vec2 size);
    Vec2 MousePosition() const { return m_mouse; }
    bool IsAnyMouseDown() const { return m_mouseDown[0] || m_mouseDown[1] || m_mouseDown[2]; }

    // ---- IGuiBackend ----
    using IGuiBackend::Text;
    bool Begin(const char* name, bool* open, GuiWindowFlags flags) override;
    void End() override;
    bool BeginChild(const char* id, const GuiVec2& size, GuiChildFlags childFlags, GuiWindowFlags flags) override;
    void EndChild() override;
    void SetNextWindowPos(const GuiVec2& position, GuiCond condition, const GuiVec2& pivot) override;
    void SetNextWindowSize(const GuiVec2& size, GuiCond condition) override;
    void SetNextWindowSizeConstraints(const GuiVec2& minimum, const GuiVec2& maximum) override;
    bool IsWindowAppearing() override;
    bool IsWindowFocused(GuiFocusedFlags flags) override;
    bool IsWindowHovered(GuiHoveredFlags flags) override;
    GuiVec2 GetWindowPos() override;
    GuiVec2 GetWindowSize() override;
    void SetNextWindowBgAlpha(float alpha) override { m_next.alpha = alpha; }
    void SetNextWindowScroll(const GuiVec2& scroll) override { m_next.scroll = ToVec(scroll); m_next.hasScroll = true; }
    bool HasNextWindowSize() override { return m_next.sizeCondition != 0; }
    const char* GetWindowTitle() override;
    bool FindWindow(const char* title, GuiWindowInfo& window) override;
    void SetWindowFocus(const char* title) override;
    bool IsWindowFocused(const char* title) override;
    bool IsAnyWindowFocused() override { return m_focused != nullptr; }
    void DockSpace() override;
    void DockWindowToArea(const char* title, int area) override;
    bool BeginToolbar(const char* id, float height, GuiWindowFlags flags) override;
    bool BeginMainMenuBar() override;
    void EndMainMenuBar() override;
    bool BeginPopupContextWindow(const char* id, GuiPopupFlags flags) override;
    void OpenPopupOnItemClick(const char* id, GuiPopupFlags flags) override;
    void OpenPopup(const char* id, GuiPopupFlags flags) override;
    bool BeginPopup(const char* id, GuiWindowFlags flags) override;
    bool BeginPopupModal(const char* name, bool* open, GuiWindowFlags flags) override;
    bool BeginPopupContextItem(const char* id, GuiPopupFlags flags) override;
    void EndPopup() override;
    void CloseCurrentPopup() override;
    bool IsPopupOpen(const char* id, GuiPopupFlags flags) override;
    bool BeginMenu(const char* label, bool enabled) override;
    void EndMenu() override;
    bool MenuItem(const char* label, const char* shortcut, bool selected, bool enabled) override;
    bool BeginTooltip() override;
    void EndTooltip() override;
    void SetTooltip(const char* text) override;
    void SetItemTooltip(const char* text) override;

    void SameLine(float offset, float spacing) override;
    void Separator() override;
    void SeparatorText(const char* label) override;
    void Spacing() override;
    void Dummy(const GuiVec2& size) override;
    void BeginGroup() override;
    void EndGroup() override;
    void AlignTextToFramePadding() override;
    void SetNextItemWidth(float width) override { m_nextWidth = width; m_hasNextWidth = true; }
    void PushItemWidth(float width) override;
    void PopItemWidth() override;
    GuiVec2 GetCursorPos() override;
    void SetCursorPos(const GuiVec2& position) override;
    GuiVec2 GetCursorScreenPos() override;
    void SetCursorScreenPos(const GuiVec2& position) override;
    GuiVec2 GetContentRegionAvail() override;
    GuiVec2 GetWindowContentRegionMax() override;
    float GetFrameHeight() override { return FrameHeight(); }
    float GetFrameHeightWithSpacing() override { return FrameHeight() + m_style.ItemSpacing.y; }
    float GetScrollX() override;
    void SetScrollX(float scroll) override;
    void SetScrollHereY(float ratio) override;
    void Indent(float width) override;
    void Unindent(float width) override;
    void PushTextWrapPos(float x) override;
    void PopTextWrapPos() override;
    bool IsRectVisible(const GuiVec2& size) override;
    float GetTextLineHeight() override { return m_lineHeight; }
    void PushClipRect(const GuiVec2& minimum, const GuiVec2& maximum, bool intersect) override;
    void PopClipRect() override;

    void PushID(const char* id) override;
    void PushID(const void* id) override;
    void PushID(int id) override;
    void PopID() override;
    GuiID GetID(const char* id) override;
    void BeginDisabled(bool disabled) override;
    void EndDisabled() override;
    void SetNextItemOpen(bool open, GuiCond condition) override;
    void SetItemOpen(const char* label, bool open) override;
    int GetStateInt(GuiID id) override;
    void SetStateInt(GuiID id, int value) override;
    void PushMixedValue() override { ++m_mixed; }
    void PopMixedValue() override { --m_mixed; }
    void SetNextItemAllowOverlap() override { m_nextOverlap = true; }
    void SetKeyboardFocusHere(int offset) override;
    void PushStyleColor(GuiCol index, const GuiVec4& color) override;
    void PopStyleColor(int count) override;
    void PushStyleVar(GuiStyleVar index, float value) override;
    void PushStyleVar(GuiStyleVar index, const GuiVec2& value) override;
    void PopStyleVar(int count) override;

    void Text(TextKind kind, const GuiVec4& color, const char* begin, const char* end) override;
    bool Button(const char* label, const GuiVec2& size) override;
    bool SmallButton(const char* label) override;
    bool InvisibleButton(const char* id, const GuiVec2& size, GuiButtonFlags flags) override;
    bool ColorButton(const char* id, const GuiVec4& color, GuiColorEditFlags flags, const GuiVec2& size) override;
    bool Checkbox(const char* label, bool* value) override;
    bool RadioButton(const char* label, bool active) override;
    bool Selectable(const char* label, bool selected, GuiSelectableFlags flags, const GuiVec2& size) override;
    bool BeginCombo(const char* label, const char* preview, GuiComboFlags flags) override;
    void EndCombo() override { EndPopup(); }
    bool Combo(const char* label, int* current, const char* const* items, int count, int maximumHeight) override;
    bool DragScalar(const char* label, GuiDataType type, void* values, int components, float speed, const void* minimum,
        const void* maximum, const char* format, GuiSliderFlags flags) override;
    bool DragFloatRange2(const char* label, float* low, float* high, float speed, float minimum, float maximum,
        const char* format, const char* formatHigh, GuiSliderFlags flags) override;
    bool SliderScalar(const char* label, GuiDataType type, void* value, const void* minimum, const void* maximum,
        const char* format, GuiSliderFlags flags) override;
    bool InputScalar(const char* label, GuiDataType type, void* value, const void* step, const void* stepFast,
        const char* format, GuiInputTextFlags flags) override;
    bool InputText(const char* label, const char* hint, char* buffer, size_t size, GuiInputTextFlags flags) override;
    bool ColorEdit(const char* label, float* color, bool alpha, GuiColorEditFlags flags) override;
    bool TreeNode(const char* label, GuiTreeNodeFlags flags) override;
    bool TreeNode(const void* id, const char* label, GuiTreeNodeFlags flags) override;
    void TreePush(const char* id) override;
    bool ArrowButton(const char* id, GuiDir direction) override;
    void LabelText(const char* label, const char* text) override;
    void TextBlock(const char* label, const char* text, const GuiVec2& size, bool scrollToBottom) override;
    void TreePop() override;
    bool CollapsingHeader(const char* label, GuiTreeNodeFlags flags) override;
    void ProgressBar(float fraction, const GuiVec2& size, const char* overlay) override;
    void Image(GuiTextureID texture, const GuiVec2& size, const GuiVec2& uv0, const GuiVec2& uv1) override;
    bool BeginTabBar(const char* id, GuiTabBarFlags flags) override;
    void EndTabBar() override;
    bool BeginTabItem(const char* label, bool* open, GuiTabItemFlags flags) override;
    void EndTabItem() override;
    bool BeginTable(const char* id, int columns, GuiTableFlags flags, const GuiVec2& size) override;
    void EndTable() override;
    void TableSetupColumn(const char* label, GuiTableColumnFlags flags, float width) override;
    void TableHeadersRow() override;
    void TableNextRow() override;
    bool TableNextColumn() override;
    bool BeginDragDropSource(GuiDragDropFlags flags) override;
    void SetDragDropPayload(const char* type, const void* data, size_t size) override;
    void EndDragDropSource() override;
    bool BeginWindowDropTarget(const char* id) override;
    bool BeginDragDropTarget() override;
    const GuiPayload* AcceptDragDropPayload(const char* type, GuiDragDropFlags flags) override;
    void EndDragDropTarget() override;

    GuiID GetItemID() override { return m_last.id; }
    bool IsItemVisible() override { return m_last.visible; }
    bool IsItemToggledOpen() override { return m_last.toggled; }
    bool IsAnyItemHovered() override { return m_hoveredId != 0 || m_hoveredBefore != 0; }
    void NameItem(const char* label) override;
    void DescribeItem(const char* tooltip) override;
    void NameRegion(const char* label, const GuiVec2& minimum, const GuiVec2& maximum) override;
    bool IsItemHovered(GuiHoveredFlags flags) override;
    bool IsItemActive() override { return m_last.id && m_activeId == m_last.id; }
    bool IsItemActivated() override { return IsItemActive() && m_activatedFrame == m_frame; }
    bool IsItemClicked(GuiMouseButton button) override;
    bool IsItemDeactivated() override;
    bool IsItemDeactivatedAfterEdit() override;
    GuiVec2 GetItemRectMin() override { return { m_last.rect.x0, m_last.rect.y0 }; }
    GuiVec2 GetItemRectMax() override { return { m_last.rect.x1, m_last.rect.y1 }; }

    bool IsAnyItemActive() override { return m_activeId != 0; }
    bool IsKeyDown(GuiKey key) override;
    bool IsKeyPressed(GuiKey key, bool repeat) override;
    const char* GetKeyName(GuiKey key) override;
    bool IsMouseDown(GuiMouseButton button) override { return m_mouseDown[button]; }
    bool IsMouseClicked(GuiMouseButton button, bool repeat) override;
    bool IsMouseDoubleClicked(GuiMouseButton button) override { return m_mouseDouble[button]; }
    bool IsMouseDragging(GuiMouseButton button, float threshold) override;
    bool IsMouseReleased(GuiMouseButton button) override { return m_mouseReleased[button]; }
    void SetClipboardText(const char* text) override { if (writeClipboard) writeClipboard(text); }
    bool IsMouseHoveringRect(const GuiVec2& minimum, const GuiVec2& maximum, bool clip) override;
    void SetMouseCursor(GuiMouseCursor cursor) override { m_cursor = cursor; }

    GuiDrawList* GetWindowDrawList() override;
    GuiDrawList* GetForegroundDrawList() override;
    GuiVec4 GetStyleColor(GuiCol index) override;
    float GetAlpha() override { return m_alpha; }
    const GuiIO& GetIO() override { return m_io; }
    const GuiStyle& GetStyle() override { return m_style; }
    const GuiViewport* GetMainViewport() override { return &m_viewport; }
    double GetTime() override { return m_time; }
    int GetFrameCount() override { return m_frame; }
    float GetFontSize() override { return m_lineHeight; }
    float Scale() override { return m_scale; }
    bool FontHasGlyph(GuiWchar codepoint) override;
    GuiVec2 CalcTextSize(const char* begin, const char* end, bool hideAfterHashes, float wrapWidth, float size) override;

    void AddSettings(GuiSettingsSection section) override;
    void SaveSettings() override { if (saveSettings) saveSettings(); }
    void MarkSettingsDirty() override { m_layoutDirty = true; }
    bool RefreshThemes(std::string* message) override;
    const std::vector<std::string>& Themes() override { return m_themeNames; }
    bool ApplyTheme(const std::string& name, std::string* error) override;
    std::string ThemeDirectory() override { return themeFolder; }
    std::vector<GuiThemeValue> ThemeValues() override;
    bool SetThemeValue(const std::string& name, const GuiVec4& value) override;
    bool IsThemeEdited() override { return m_themeEdited; }
    bool SaveTheme(const std::string& name, std::string* error) override;
    bool DeleteTheme(const std::string& name, std::string* error) override;

private:
    struct Event
    {
        enum class Kind : uint8_t { Move, Leave, Button, Wheel, Key, Text, FocusLost } kind = Kind::Move;
        int code = 0;
        bool down = false;
        Vec2 value;
    };

    struct Layout
    {
        Vec2 cursor, start, maximum;        // screen pixels; `maximum` is the content's far corner
        Vec2 previousEnd;                   // of the last line: right end of its last item, its top
        float lineHeight = 0.f, previousHeight = 0.f;
        float baseline = 0.f, previousBaseline = 0.f;
        float indent = 0.f;
        bool sameLine = false, menuBar = false;
        float cell = 0.f;                   // where SameLine(offset) counts from, for table cells and groups
        Rect work;                          // where content goes; its right edge ends rows
        std::vector<float> itemWidths, wraps;
        // The field of this line that filled it, and what followed it (Trailing).
        Id fillId = 0;
        float fillRight = 0.f;
    };

    struct Window
    {
        std::string name;
        Id id = 0;
        GuiWindowFlags flags = 0;
        GuiChildFlags childFlags = 0;
        enum class Role : uint8_t { Window, Child, Popup, Menu, Modal, Tooltip, Bar } role = Role::Window;
        Window* parent = nullptr;           // of a child region, or what a popup was opened from
        Window* root = this;                // without the child regions
        Window* owner = nullptr;            // the window whose code began it
        Window* host = nullptr;             // the dock frame that a docked window lies in; null: the main dock space
        bool* begunOpen = nullptr;
        int lastFrame = -10, begun = 0, bornFrame = 0, order = 0;
        bool appearing = false, skip = false, hidden = false, saved = false, placed = false;
        bool apart = false;                 // on a Surface of its own, or on its owner's
        bool byUser = false;                // the user chose its place
        bool handled = false;               // moved or resized in this frame
        int fitX = 0, fitY = 0;             // frames in which it takes its content's size
        Vec2 position, size, lastSize, padding;
        Rect rect, inner, title;            // `inner`: without title and scrollbars
        Rect clip, outerClip;               // what shows of its content; what shows of all of it
        Vec2 scroll, scrollGoal, shownScroll;
        Vec2 content;                       // of the last frame
        Vec2 scrollTo;                      // a height in the content, and where in the window to show it (0 top, 1 bottom)
        bool scrollPending = false, scrollAtOnce = false;
        Vec2 ScrollLimit() const
        {
            return { std::max(content.x + padding.x * 2.f - inner.Width(), 0.f), std::max(content.y + padding.y * 2.f - inner.Height(), 0.f) };
        }
        bool barX = false, barY = false, closing = false;
        float alpha = 1.f;
        float scale = 1.f;                  // on a screen with another scaling, as a factor of the main surface's
        Vec2 smallest, largest;
        Id dock = 0;
        std::unique_ptr<DrawList> ownList;
        std::unique_ptr<DrawList> dim;      // of a modal window, over all that lies below it
        DrawList* draw = nullptr;
        std::unique_ptr<GuiDrawList> adapter;
        Layout layout;
        std::vector<Id> ids;
        std::unordered_map<Id, int> state;
        Vec2 grab;                          // while it is dragged or resized
    };

    struct NextWindow
    {
        Vec2 position, pivot, size, minimum, maximum, scroll;
        GuiCond positionCondition = 0, sizeCondition = 0;
        bool constrained = false, hasScroll = false;
        float alpha = 1.f;
    };

    struct Popup
    {
        Id id = 0;
        Window* window = nullptr;
        Window* opener = nullptr;
        Vec2 position;
        Rect anchor;                        // a menu or combo opens beside it
        enum class Place : uint8_t { Mouse, Below, Beside, Center } place = Place::Mouse;
        int openFrame = 0, begunFrame = 0;
        bool menu = false, modal = false;
        float minimumWidth = 0.f;
    };

    struct Item
    {
        Id id = 0;
        Rect rect, clip;
        bool visible = false, toggled = false, edited = false, disabled = false;
        Id group = 0;
        int record = -1;
    };

    struct Group
    {
        Vec2 cursor, maximum;
        float indent = 0.f, lineHeight = 0.f, baseline = 0.f, startX = 0.f;
        float cell = 0.f;
        bool sameLine = false;
        int touches = 0;
        Vec2 previousEnd;
    };

    struct TextEdit
    {
        Id id = 0;
        std::string text, original;
        size_t cursor = 0, anchor = 0;
        float scroll = 0.f, blink = 0.f;
        Vec2 caret;
        bool number = false, selecting = false, changed = false;
        int startFrame = 0, seenFrame = 0;
        std::vector<std::pair<std::string, size_t>> undo, redo;
        bool typing = false;                // the last change was typed: more letters join its undo step
    };

    static constexpr size_t NoStripe = ~size_t(0);
    struct Column
    {
        std::string label;
        GuiTableColumnFlags flags = 0;
        float width = 0.f, given = 0.f, share = 0.f, content = 0.f, contentNow = 0.f;
        bool sized = false;                 // by the user
        float x0 = 0.f, x1 = 0.f;
    };
    struct Table
    {
        Id id = 0;
        std::vector<Column> columns;
        GuiTableFlags flags = 0;
        int setup = 0, column = -1, row = -1, lastFrame = -10;
        Rect outer;
        float rowTop = 0.f, rowBottom = 0.f, headerHeight = 0.f, bodyTop = 0.f;
        bool child = false, rowOpen = false, cellOpen = false, laidOut = false, clipPushed = false;
        Layout saved;
        Window* window = nullptr;
        Vec2 cellPadding;
        size_t stripe = NoStripe;           // the row's background (DrawList::PlaceBox)
    };
    // Tabs that do not fit: the longest get shorter, then the strip scrolls.
    struct TabStrip { float scroll = 0.f, cap = 1e6f, hidden = 0.f; Id shown = 0; };
    struct TabBar
    {
        struct Tab { Id id = 0; float width = 0.f; int seen = 0; bool closable = false; std::string label; };
        Id id = 0;
        std::vector<Tab> tabs;
        Id selected = 0, next = 0, window = 0;
        int lastFrame = -10;
        Rect rect;
        float x = 0.f;
        TabStrip strip;
    };
    struct DockNode
    {
        Id id = 0, parent = 0, first = 0, second = 0;
        bool horizontal = true;             // the parts lie beside each other
        float ratio = .5f;                  // the first part's share
        Rect rect;
        std::vector<Id> windows;
        Id selected = 0;
        bool central = false, visible = false;
        TabStrip strip;
        Rect tabs;
        float pixels = 0.f;                 // size at 100 % of the part beside the central one; 0: by ratio
        bool IsLeaf() const { return !first; }
    };
    // A floating window with docked panels of its own: made when a panel is dropped on a floating one, gone when one is left.
    struct DockFrame
    {
        int number = 0;
        Id root = 0, window = 0;
        bool sized = false;                 // its window has its place, given or from the layout file
        Vec2 position, size;                // from the layout file
    };
    struct ScaleBackup { size_t depth = 0; float scale = 1.f, lineHeight = 0.f, childRounding = 0.f; Theme theme; GuiStyle style; };
    struct WindowSettings { Vec2 position, size; Id dock = 0; std::string name; };
    struct StyleBackup { GuiStyleVar index = 0; Vec2 value; };
    struct Animation { float value = 0.f; int frame = 0; };
    struct DragDrop
    {
        bool active = false, sourceOpen = false, tooltip = false, delivering = false, targetIsWindow = false;
        std::string type;
        std::vector<uint8_t> data;
        Id source = 0;
        int acceptedFrame = -1;
        Rect target;
    };
    class ListAdapter;

    // ---- Frame and input (Context.cpp) ----
    void ReadEvents();
    void ClearOutside();
    bool IsOutside() const { return m_current == &m_outside; }
    void UpdateMouseWheel();
    void FindHoveredWindow();
    // Where a window may be: the main surface, or the screen around a point.
    Rect RoomAt(bool apart, Vec2 point) const;
    bool CanBeReached(const Window& window) const;
    void ChooseSurface(Window& window, const Window* opener);
    void CollectOutput();
    Window* FindById(Id id) const;
    Window& GetOrCreate(const char* name, Id id);
    void BringToFront(Window* window);
    void Focus(Window* window);
    void DrawWindowFrame(Window& window, bool* open, bool titleBar);
    void MoveAndResize(Window& window, bool titleBar);
    void BeginContent(Window& window);
    void DrawScrollbars(Window& window);
    bool BeginWindow(const char* name, Id id, Window::Role role, Window* parent, bool* open, GuiWindowFlags flags);
    int Layer(const Window& window) const;
    void ClosePopupsTo(size_t count);
    bool BeginPopupId(Id id, const char* title, bool* open, GuiWindowFlags flags, bool modal, bool menu);
    void OpenPopupId(Id id, Popup::Place place, const Rect& anchor, float minimumWidth, bool menu);
    bool IsWithin(const Window* window, const Window* ancestor) const;
    bool PopupBlocks(const Window* window) const;

    // ---- Layout and items (ContextLayout.cpp) ----
    Window& Current() { return *m_current; }
    DrawList& Draw() { return *m_current->draw; }
    void ItemSize(Vec2 size, float baseline = -1.f);
    bool ItemAdd(const Rect& rect, Id id);
    bool ItemHoverable(const Rect& rect, Id id);
    void NewLine();
    float FrameHeight() const { return m_lineHeight + m_style.FramePadding.y * 2.f; }
    float DefaultWidth();
    struct Row { Rect field; float labelWidth = 0.f; bool labelLeft = false; Vec2 origin; };
    // Places a labelled field: the label in a column at the left when the row has room for one, else at the right.
    Row FieldRow(const char* label, Id id, float height = 0.f);
    void FieldLabel(const Row& row, const char* label);
    void SetActive(Id id);
    void MarkEdited();
    float Animate(Id id, bool on, float speed = 16.f);
    Id MakeId(std::string_view label) const { return Hash(label, m_current->ids.back()); }
    static std::string_view Visible(const char* label, const char* end = nullptr);
    float TextWidth(std::string_view text, FontFace face = FontFace::Regular, float size = 0.f);
    void DrawLabel(Vec2 position, const Color& color, std::string_view text, FontFace face = FontFace::Regular, float size = 0.f);
    // One line inside a rectangle, vertically centred; `align` 0 left to 1 right. Cut with an ellipsis when it is too long.
    void DrawTextIn(const Rect& rect, const Color& color, std::string_view text, float align = 0.f,
        FontFace face = FontFace::Regular, float size = 0.f);
    float WrapLines(std::string_view text, float width, const std::function<void(std::string_view, float)>& line);
    Color Style(GuiCol index) const { return m_colors[index].Faded(m_alpha); }
    Color Tint(const Color& color) const { return color.Faded(m_alpha); }
    bool Record(WidgetKind kind, const char* label, std::string value = {}, bool checked = false, bool open = false);

    // ---- Widgets ----
    struct ButtonState { bool hovered = false, held = false, pressed = false; };
    ButtonState ButtonBehavior(const Rect& rect, Id id, GuiButtonFlags buttons = 1, bool onPress = false);
    bool ButtonSized(const char* label, Vec2 size, Vec2 padding);
    void DrawFrame(const Rect& rect, Id id, bool hovered, bool focused);
    void DrawCheck(const Rect& box, const Color& color, float amount);
    void DrawChevron(Vec2 center, float size, float turn, const Color& color, float width = 1.4f);
    bool TreeNodeId(Id id, const char* label, GuiTreeNodeFlags flags);
    // Numbers of any GuiDataType as doubles.
    static double ReadNumber(GuiDataType type, const void* value);
    static bool WriteNumber(GuiDataType type, void* value, double number);
    static std::string FormatNumber(GuiDataType type, double value, const char* format);
    static double RoundToFormat(double value, const char* format);
    static size_t TypeSize(GuiDataType type) { return type == GuiDataType_Double ? 8u : 4u; }
    bool DragField(Id id, const Rect& rect, GuiDataType type, void* value, float speed, const void* minimum,
        const void* maximum, const char* format, GuiSliderFlags flags, const Color* stripe, const char* label);
    bool NumberTyping(Id id, const Rect& rect, GuiDataType type, void* value, const void* minimum, const void* maximum,
        const char* format, GuiSliderFlags flags);
    // Edits `text` in place while `id` has the keyboard. Returns true when it changed; `submitted` on Enter.
    bool EditText(Id id, const Rect& rect, std::string& text, size_t capacity, const char* hint, GuiInputTextFlags flags,
        bool& submitted, bool number);
    void StartEdit(Id id, const std::string& text, bool selectAll, bool number);
    void PushUndo(bool typing);
    void ColorPicker(float* color, bool alpha, bool& changed);
    void DrawColor(const Rect& rect, const float* color, bool alpha, float radius);
    float TabWidth(std::string_view label, bool closable);
    void FitTabs(TabStrip& strip, const std::vector<std::pair<Id, float>>& tabs, Id selected, const Rect& rect);
    void FadeTabs(const TabStrip& strip, const Rect& rect, const Color& below);
    bool DrawTab(const Rect& rect, Id id, std::string_view label, bool selected, bool focused, bool closable, bool& pressed);
    float EmOf(float height) const;         // the em size of text that is `height` pixels high
    float* StyleValue(GuiStyleVar index, int& components);
    Column& CurrentColumn(Table& table) { return table.columns[static_cast<size_t>(table.column)]; }
    void LayoutColumns(Table& table);
    void EndCell(Table& table);
    void EndRow(Table& table);
    void BeginCell(Table& table, int column);

    // ---- Docking (ContextDocking.cpp) ----
    DockNode* Node(Id id);
    DockNode& NewNode();
    Id SplitNode(Id node, DockSide side, float ratio);     // the new, empty part
    void DockTo(Id windowId, const std::string& name, Id node, DockSide side, float ratio);
    void SetDock(Id windowId, Id node);
    void RemoveFromDock(Id windowId);
    void CollapseNode(Id node);
    void LayoutNode(Id node, const Rect& rect);
    bool UpdateNodeVisibility(Id node);
    bool HoldsCentral(Id node);
    void DrawNode(Id node);
    Id RootOf(Id node);
    void ReplaceRoot(Id before, Id after);
    DockFrame* FrameAt(Id node);            // the frame whose tree the node is in; null: the main dock space
    bool IsFrame(Id window) const;
    float ScaleFor(const Window& window, const Window* opener) const;
    void EnterScale(float factor);          // until the End of the window begun last
    static Rect AtMainScale(const Window& window);              // its place without its screen's scaling
    DockFrame& NewFrame(int number = 0);
    Id MakeFrame(Window& window);           // from a floating window; its leaf
    void PlaceFrameWindow(DockFrame& frame, Vec2 position, Vec2 size);
    void UpdateFrames();                    // ends those with one panel or none
    void DrawFrames();
    void DockFrameTo(Id frameRoot, Id target, DockSide side, float ratio);
    std::vector<Id> WindowsIn(Id node);
    const Window& OnSurfaceOf(const Window& window) const;     // whose Surface it is drawn on when it is apart
    void DrawSplitter(DockNode& node);
    void ReadLayout(const std::string& text, bool windows);
    void ReadSection(const GuiSettingsSection& section);
    void WriteNode(std::string& text, Id node) const;
    Id FindNodeOf(const std::string& name);
    Id CentralNode();
    void UpdateDockDrag();

    FontAtlas& m_fonts;
    Theme m_theme;
    std::string m_themeName;
    std::vector<std::string> m_themeNames;
    Theme m_baseTheme;                      // as it was given: at 100 %
    float m_baseScale = 1.f;                // of the main surface; m_scale is that of the window begun last
    std::vector<ScaleBackup> m_scaleStack;
    float m_scale = 1.f, m_lineHeight = 17.f, m_alpha = 1.f;
    Color m_colors[GuiCol_COUNT];
    GuiStyle m_style;
    float m_childRounding = 0.f, m_frameBorder = 0.f, m_unusedStyle[2] = {};
    std::vector<Theme> m_themes;
    std::optional<Theme> m_pendingTheme;    // for the next frame: colours may be pushed now
    bool m_themeEdited = false;
    std::vector<std::pair<GuiCol, Color>> m_colorStack;
    std::vector<StyleBackup> m_styleStack;

    std::vector<Event> m_events;
    GuiIO m_io;
    GuiViewport m_viewport;
    int m_frame = 0;
    double m_time = 0.0;
    float m_delta = 1.f / 60.f;
    Vec2 m_surface, m_mouse{ -10000.f, -10000.f }, m_mouseBefore{ -10000.f, -10000.f };
    bool m_mouseDown[3] = {}, m_mouseClicked[3] = {}, m_mouseReleased[3] = {}, m_mouseDouble[3] = {};
    double m_clickTime[3] = { -10., -10., -10. };
    float m_mouseHeld[3] = {};
    Vec2 m_wheel;
    std::vector<uint32_t> m_typed;
    struct KeyState { bool down = false, pressed = false, repeated = false; float held = 0.f; };
    std::vector<KeyState> m_keys;
    GuiMouseCursor m_cursor = GuiMouseCursor_Arrow;

    std::unordered_map<Id, std::unique_ptr<Window>> m_windows;
    std::vector<Window*> m_order;           // floating windows, back to front
    std::vector<Window*> m_begunOrder;      // every window and region of this frame
    std::vector<Window*> m_lastBegunOrder;
    std::vector<Window*> m_drawn;           // windows without their regions, back to front
    std::vector<Window*> m_stack;
    std::vector<const DrawList*> m_output;
    std::vector<Surface> m_surfaces;
    std::vector<Rect> m_screens;
    std::vector<float> m_scales;
    bool m_windowsLeave = false;
    Window m_outside;                       // current while no window is: calls are allowed there, nothing shows
    Window* m_current = &m_outside;
    Window* m_hoveredWindow = nullptr;      // the innermost region under the mouse
    Window* m_focused = nullptr;
    Window* m_moving = nullptr;
    Id m_focusWindow = 0;                   // takes the focus when it appears
    NextWindow m_next;
    std::vector<Popup> m_popups;
    std::vector<size_t> m_popupStack;       // popups between Begin and End
    std::vector<Id> m_closedPopups;         // by this press: the same click does not open them again
    bool m_closeAllPopups = false, m_closeMenus = false;
    int m_tooltips = 0;
    Id m_menuHover = 0;
    float m_menuHoverTime = 0.f;
    float m_barTop = 0.f;                   // menu bar and toolbars take this much from the surface
    DrawList m_foreground, m_background;
    std::unique_ptr<GuiDrawList> m_foregroundAdapter;

    Item m_last;
    std::vector<Group> m_groups;
    Id m_hoveredId = 0, m_hoveredBefore = 0, m_overlapId = 0;
    Id m_activeId = 0;
    int m_activatedFrame = 0, m_activeButton = 0;
    bool m_activeSeen = false, m_activeEdited = false;
    Id m_deactivatedId = 0;
    int m_deactivatedFrame = 0;
    bool m_deactivatedEdited = false;
    // How often a held or released item was drawn, and which: groups pass it on as theirs.
    int m_touches = 0;
    Id m_touchedId = 0;
    Window* m_activeWindow = nullptr;
    Vec2 m_activeOffset;
    double m_dragValue = 0.0;
    int m_disabled = 0, m_mixed = 0;
    std::vector<bool> m_disabledStack;
    float m_nextWidth = 0.f;
    bool m_hasNextWidth = false, m_nextOverlap = false;
    int m_nextOpen = -1;
    GuiCond m_nextOpenCondition = 0;
    int m_focusRequest = 0;                 // 1: the next field takes the keyboard
    Id m_focusId = 0, m_typeRequest = 0, m_previousField = 0;
    Id m_hoverTimeId = 0;
    float m_hoverTime = 0.f;
    int m_hoverTimeFrame = 0;
    std::unordered_map<Id, Animation> m_animations;
    std::unordered_map<Id, float> m_trailing;       // by field: the room for what follows it on its line
    std::unordered_map<Id, int> m_trailingSeen;
    std::pair<Id, float> m_pendingFill{};
    bool m_animating = false, m_wantFrame = false;
    TextEdit m_edit;
    DragDrop m_drag;
    Id m_dragCandidate = 0;
    struct BlockSelection { Id id = 0; size_t begin = 0, end = 0; } m_blockSelection;
    GuiPayload m_payload;
    std::vector<Table*> m_tableStack;
    std::unordered_map<Id, std::unique_ptr<Table>> m_tables;
    std::vector<TabBar*> m_tabStack;
    std::unordered_map<Id, std::unique_ptr<TabBar>> m_tabBars;
    float m_pickerHue = 0.f, m_pickerSaturation = 0.f;
    std::string m_pickerHex;
    bool m_showAxes = true;
    std::unordered_map<Id, std::vector<float>> m_savedTables;

    std::unordered_map<Id, DockNode> m_nodes;
    Id m_dockRoot = 0, m_nextNode = 1;
    std::vector<DockFrame> m_frames;
    Rect m_dockArea;
    bool m_dockUsed = false;
    std::vector<std::string> m_homeless;    // docked before a reset, and not in the default layout
    std::pair<Id, Vec2> m_undock{};         // a tab pulled out of its strip, and its size as a window

    std::unordered_map<Id, WindowSettings> m_savedWindows;
    std::vector<GuiSettingsSection> m_sections;
    std::string m_loadedLayout;
    bool m_layoutDirty = false;

    bool m_recordNext = false, m_recording = false;
    uint64_t m_recordSerial = 0;
    std::vector<RecordedWidget> m_recorded;
};
}
