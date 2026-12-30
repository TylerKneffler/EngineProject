#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// The editor's UI as a command sees it: what was drawn in one frame, and input
// that replaces the user's while a command works. Standard library only; each
// UI package implements it (UI/Base/Editor/BaseUiAutomation.h).
namespace Engine::Editor
{
struct UiRect
{
    float left = 0.f, top = 0.f, right = 0.f, bottom = 0.f;
    bool Contains(float x, float y) const { return x >= left && x < right && y >= top && y < bottom; }
    bool IsEmpty() const { return right <= left || bottom <= top; }
};

enum class UiWindowKind { Window, Popup, Menu, MenuBar, Tooltip, DockHost };

struct UiWindow
{
    std::string name;               // as the code names it, "File###Menu_00"
    UiWindowKind kind = UiWindowKind::Window;
    uint32_t id = 0;
    UiRect rect;                    // desktop pixels
    UiRect viewport;                // of the operating system window it is in
    uint32_t viewportId = 0;
    void* nativeWindow = nullptr;   // that window's handle
    uint32_t dock = 0;              // the dock node, shared by the tabs in it; 0 when it floats
    uint32_t host = 0;              // the floating window with docked panels that it lies in; 0: the main dock space
    bool front = false;             // drawn; false for a tab behind another one
    bool focused = false;
    bool collapsed = false;
};

enum class UiItemKind { Text, Button, Checkbox, Radio, Field, Combo, Tree, Menu, MenuItem, Other };

struct UiItem
{
    UiItemKind kind = UiItemKind::Other;
    int window = -1;                // index into UiSnapshot::windows
    uint32_t id = 0;                // 0 for plain text and for regions that are no widget
    uint32_t owner = 0;             // the window or child region it was drawn in
    std::vector<uint32_t> path;     // the IDs above it, outermost first
    std::string label;              // as the code names it, "Apply##2"
    std::string tooltip;
    std::string value;              // what a field or a combo shows
    UiRect rect, clip;              // desktop pixels; the clip is what can be seen of its region
    bool enabled = true;
    bool checked = false;
    bool open = false;              // a tree node or menu
};

struct UiSnapshot
{
    uint64_t serial = 0;            // counts recorded frames; 0: none yet
    std::vector<UiWindow> windows;  // back to front
    std::vector<UiItem> items;      // in the order they were drawn
    std::vector<int> popups;        // open popups and menus, outermost first
};

// One frame of input.
struct UiInput
{
    bool hasPosition = false;
    float x = 0.f, y = 0.f;         // desktop pixels
    uint32_t viewportId = 0;
    std::vector<std::pair<std::string, bool>> keys;     // key names as IsKey takes them, or Ctrl, Shift, Alt; true: down
    int button = -1;                // 0 left, 1 right, 2 middle
    bool down = false;
    float wheel = 0.f;
    std::string text;               // UTF-8
};

enum class UiDockSide { Tab, Left, Right, Top, Bottom };

// Main thread, between frames.
class IUiAutomation
{
public:
    virtual ~IUiAutomation() = default;

    // Records the next frame that is drawn. It also submits what is scrolled out
    // of view, so it costs more than other frames; ask only when needed.
    virtual void Record() = 0;
    virtual const UiSnapshot& Snapshot() const = 0;
    // The ID of a label below another ID, to address widgets that show no label.
    virtual uint32_t HashLabel(const std::string& label, uint32_t parent) const = 0;

    // Takes over mouse and keyboard of the UI; the user's cursor and other
    // programs are not affected. False while the user is pressing something.
    virtual bool TakeInput() = 0;
    // Lets go of everything held and puts the pointer back.
    virtual void ReturnInput() = 0;
    // For the next frame. Only after TakeInput.
    virtual void Send(UiInput input) = 0;
    virtual bool IsKey(const std::string& name) const = 0;

    // These take effect in the next frame.
    virtual void FocusWindow(const std::string& name) = 0;      // brings its tab to the front
    virtual void ClosePopups() = 0;
    virtual void ScrollTo(const UiItem& item) = 0;
    virtual bool ScrollBy(uint32_t owner, float lines) = 0;     // a huge number goes to the end
    virtual void StartTyping(const UiItem& item) = 0;           // sliders and drag fields turn into a text field

    virtual uint32_t TypingInto() const = 0;                    // the text field with the keyboard, or 0
    virtual bool IsTypingNumber() const = 0;                    // it is a slider's or drag field's
    virtual void StopTyping() = 0;
    virtual std::string WindowUnderPointer() const = 0;

    // ---- Layout ----
    // `ratio` is the new part's share of the target when it is split.
    virtual bool Dock(const std::string& window, const std::string& target, UiDockSide side, float ratio,
        std::string& error) = 0;
    virtual void Undock(const std::string& window) = 0;
    // Desktop pixels; width and height 0 keep the size.
    virtual void PlaceWindow(const std::string& window, float x, float y, float width, float height) = 0;
    virtual void ResetLayout() = 0;
    virtual bool SaveLayout(const std::string& file, std::string& error) = 0;
    virtual bool LoadLayout(const std::string& file, std::string& error) = 0;
};
}
