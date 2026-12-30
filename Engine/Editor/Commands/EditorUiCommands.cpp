#include "pch.h"
#include "Core/Renderers/IEditorRenderer.h"
#include "Editor/Commands/UiTask.h"

#include "Editor/Core/Paint/PngPaintWriter.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/Input/EditorKeyBindings.h"
#include "Editor/State/EditorState.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <tuple>

namespace Engine::Editor
{
using namespace Engine::Commands;
namespace fs = std::filesystem;

namespace
{
using Clock = UiTask::Clock;
// A recorded frame costs more than others, so waiting does not record each one.
constexpr auto LookPause = std::chrono::milliseconds(100);

bool ReadOnOff(const std::string& typed, bool& on)
{
    const std::string text = Lower(typed);
    on = text == "on" || text == "true" || text == "1" || text == "yes";
    return on || text == "off" || text == "false" || text == "0" || text == "no";
}

bool ReadNumber(const std::string& text, double& number)
{
    char* end = nullptr;
    number = std::strtod(text.c_str(), &end);
    return end != text.c_str();
}

std::pair<float, float> ReadPair(const std::string& text, const char* name)
{
    double first = 0., second = 0.;
    const size_t comma = text.find(',');
    if (comma == std::string::npos || !ReadNumber(text, first) || !ReadNumber(text.substr(comma + 1), second))
        throw UiFailure{ std::string("--") + name + " takes two numbers: 0.5,0.5", UsageError };
    return { static_cast<float>(first), static_cast<float>(second) };
}

const CommandArgument WindowArgument{ "window", ArgumentType::String,
    "its title; 'menubar' for the main menu, 'popup' for the open popup or menu", true, true };
const CommandArgument ItemArgument{ "item", ArgumentType::String,
    "its label, tooltip, the code's labels with / between them, or #id", true, true };
const CommandArgument IndexArgument{ "index", ArgumentType::Integer, "which one, from 1, when several fit" };
const CommandArgument UnderArgument{ "under", ArgumentType::String, "only below this header or tree node" };

UiTarget Target(const CommandArguments& arguments)
{
    UiTarget target{ arguments.String("window"), arguments.String("item"), arguments.String("under"), arguments.Integer("index") };
    if (arguments.Has("index") && target.index < 1) throw UiFailure{ "--index counts from 1.", UsageError };
    return target;
}

// ---- Reading ---------------------------------------------------------------
void Windows(UiTask& task, const CommandArguments&)
{
    task.Look();
    task.Then([&task]
    {
        const UiSnapshot& snapshot = task.ui.Snapshot();
        JsonValue windows = JsonValue::MakeArray();
        std::string text;
        for (auto window = snapshot.windows.rbegin(); window != snapshot.windows.rend(); ++window)
        {
            if (window->kind == UiWindowKind::DockHost) continue;
            std::string state = UiWindowKindName(window->kind);
            if (!window->front) state += ", behind another tab";
            if (window->focused) state += ", focused";
            if (window->collapsed) state += ", collapsed";
            if (window->kind == UiWindowKind::Window && !window->dock) state += ", floating";
            text += (text.empty() ? "" : "\n") + UiWindowTitle(*window) + "  (" + state + ")";
            JsonValue entry = JsonValue::MakeObject();
            entry.Set("title", JsonValue(UiWindowTitle(*window)));
            entry.Set("name", JsonValue(window->name));
            entry.Set("kind", JsonValue(UiWindowKindName(window->kind)));
            entry.Set("front", JsonValue(window->front));
            entry.Set("focused", JsonValue(window->focused));
            entry.Set("docked", JsonValue(window->dock != 0));
            entry.Set("rect", ToJson(window->rect));
            windows.Push(std::move(entry));
        }
        JsonValue data = JsonValue::MakeObject();
        data.Set("windows", std::move(windows));
        task.result = CommandResult::Success(text, std::move(data));
        return true;
    });
}

// Widgets of a tab behind another are only drawn once it is in front.
void BringForward(UiTask& task, const std::string& name)
{
    task.Look();
    task.Then([&task, name]
    {
        const UiWindow& window = task.Window(name);
        if (window.front && !window.collapsed) return true;
        if (window.collapsed) throw UiFailure{ UiWindowTitle(window) + " is collapsed." };
        task.ui.FocusWindow(window.name);
        task.Frames(2);
        task.Look();
        return true;
    });
}

void Tree(UiTask& task, const CommandArguments& arguments)
{
    const std::string name = arguments.String("window");
    const int limit = arguments.Integer("limit", 200);
    if (limit < 1) throw UiFailure{ "--limit must be at least 1.", UsageError };
    BringForward(task, name);
    task.Then([&task, name, limit]
    {
        JsonValue items = JsonValue::MakeArray();
        const std::string text = task.Listing(task.Window(name), static_cast<size_t>(limit), items);
        JsonValue data = JsonValue::MakeObject();
        data.Set("items", std::move(items));
        task.result = CommandResult::Success(text, std::move(data));
        return true;
    });
}

void Find(UiTask& task, const CommandArguments& arguments)
{
    const std::string text = arguments.String("text"), name = arguments.String("window");
    if (name.empty()) task.Look();
    else BringForward(task, name);
    task.Then([&task, text, name]
    {
        const UiSnapshot& snapshot = task.ui.Snapshot();
        const int only = name.empty() ? -1 : static_cast<int>(&task.Window(name) - snapshot.windows.data());
        const std::string wanted = Lower(text);
        JsonValue items = JsonValue::MakeArray();
        std::string found;
        for (const UiItem& item : snapshot.items)
        {
            if (only >= 0 && item.window != only) continue;
            if (Lower(item.label).find(wanted) == std::string::npos && Lower(item.tooltip).find(wanted) == std::string::npos &&
                Lower(item.value).find(wanted) == std::string::npos) continue;
            found += (found.empty() ? "" : "\n") + UiWindowTitle(snapshot.windows[static_cast<size_t>(item.window)]) + ": " +
                DescribeUiItem(item) + task.Above(item);
            items.Push(ToJson(item, snapshot));
        }
        if (found.empty())
            throw UiFailure{ "Nothing that is drawn now contains '" + text + "'. Tabs behind others, closed sections and closed menus are not searched." };
        JsonValue data = JsonValue::MakeObject();
        data.Set("items", std::move(items));
        task.result = CommandResult::Success(found, std::move(data));
        return true;
    });
}

void Get(UiTask& task, const CommandArguments& arguments)
{
    const UiTarget target = Target(arguments);
    BringForward(task, target.window);
    task.Then([&task, target]
    {
        const UiItem& item = task.Item(target, true);
        task.result = CommandResult::Success(DescribeUiItem(item), ToJson(item, task.ui.Snapshot()));
        return true;
    });
}

// ---- Mouse -----------------------------------------------------------------
std::vector<std::string> Modifiers(const CommandArguments& arguments)
{
    std::vector<std::string> keys;
    if (arguments.Flag("ctrl")) keys.push_back("Ctrl");
    if (arguments.Flag("shift")) keys.push_back("Shift");
    if (arguments.Flag("alt")) keys.push_back("Alt");
    return keys;
}

UiAim Aim(const CommandArguments& arguments, const char* name)
{
    UiAim aim;
    if (!arguments.Has(name)) return aim;
    std::tie(aim.across, aim.down) = ReadPair(arguments.String(name), name);
    if (aim.across < 0.f || aim.across > 1.f || aim.down < 0.f || aim.down > 1.f)
        throw UiFailure{ std::string("--") + name + " is a share of the widget: 0,0 is its top left, 1,1 its bottom right.", UsageError };
    aim.exact = true;
    return aim;
}

void ClickItem(UiTask& task, const CommandArguments& arguments)
{
    const UiTarget target = Target(arguments);
    const UiAim aim = Aim(arguments, "at");
    if (target.item.empty() && !aim.exact)
        throw UiFailure{ "Name a widget, or add --at 0.5,0.5 to click in the window itself.", UsageError };
    task.Take();
    task.Approach(target, aim);
    task.RememberWindows();
    task.Click(arguments.Flag("right") ? 1 : 0, arguments.Flag("double"), Modifiers(arguments));
    task.ReportWindows("Clicked " + (target.item.empty() ? target.window : target.item) + ".");
}

void Drag(UiTask& task, const CommandArguments& arguments)
{
    const UiTarget from = Target(arguments);
    const bool by = arguments.Has("by");
    if (by == arguments.Has("to")) throw UiFailure{ "Give --to with a widget or --by with pixels, one of them.", UsageError };
    const auto offset = by ? ReadPair(arguments.String("by"), "by") : std::pair<float, float>{};
    const UiAim aim = Aim(arguments, "at"), drop = Aim(arguments, "drop");
    UiTarget to{ arguments.String("to-window", from.window), arguments.String("to"), {}, 0 };
    task.Take();
    task.Approach(from, aim);
    task.Look();
    task.RememberWindows();
    task.Then([&task, from, to, by, offset, drop, modifiers = Modifiers(arguments)]
    {
        float x = task.pointerX + offset.first, y = task.pointerY + offset.second;
        uint32_t viewport = task.pointerViewport;
        if (!by)
        {
            const UiItem& item = task.Item(to);
            const UiWindow& window = task.Window(to.window);
            x = item.rect.left + (item.rect.right - item.rect.left) * drop.across;
            y = item.rect.top + (item.rect.bottom - item.rect.top) * drop.down;
            viewport = window.viewportId;
            if (!window.front || !item.clip.Contains(x, y))
                throw UiFailure{ DescribeUiItem(item) + " is not in view. 'engine layout focus' and 'engine ui scroll' bring it there; both ends must show." };
        }
        std::vector<std::pair<std::string, bool>> down, up;
        for (const std::string& key : modifiers) { down.push_back({ key, true }); up.push_back({ key, false }); }
        task.Keys(std::move(down));
        task.Button(0, true);
        constexpr int moves = 8;
        const float beginX = task.pointerX, beginY = task.pointerY;
        for (int move = 1; move <= moves; ++move)
        {
            const float share = static_cast<float>(move) / moves;
            task.Then([&task, share, beginX, beginY, x, y, viewport]
            {
                // The UI finds the window below by itself; the viewport is for floating panels.
                task.MoveTo(beginX + (x - beginX) * share, beginY + (y - beginY) * share, viewport);
                return true;
            });
            task.Frames(1);
        }
        // The target highlights one frame after the pointer gets there.
        task.Frames(2);
        task.Button(0, false);
        task.Keys(std::move(up));
        task.Frames(2);
        return true;
    });
    task.ReportWindows("Dragged " + (from.item.empty() ? from.window : from.item) + ".");
}

void Scroll(UiTask& task, const CommandArguments& arguments)
{
    const UiTarget target = Target(arguments);
    if (arguments.Has("to") + arguments.Has("by") + !target.item.empty() != 1)
        throw UiFailure{ "Give a widget to scroll to, --to top or bottom, or --by lines, one of them.", UsageError };
    const float lines = arguments.Has("by") ? static_cast<float>(arguments.Number("by"))
        : arguments.String("to") == "top" ? -1.e9f : 1.e9f;
    BringForward(task, target.window);
    task.Then([&task, target, lines]
    {
        if (!target.item.empty()) task.ui.ScrollTo(task.Item(target, true));
        else
        {
            // Of several scrolling regions, the one with the most widgets.
            const UiWindow& window = task.Window(target.window);
            const int index = static_cast<int>(&window - task.ui.Snapshot().windows.data());
            std::map<uint32_t, int> owners{ { window.id, 0 } };
            for (const UiItem& item : task.ui.Snapshot().items)
                if (item.window == index && item.owner) ++owners[item.owner];
            std::vector<std::pair<int, uint32_t>> order;
            for (const auto& [owner, count] : owners) order.push_back({ count, owner });
            std::sort(order.rbegin(), order.rend());
            if (std::none_of(order.begin(), order.end(), [&](const auto& entry) { return task.ui.ScrollBy(entry.second, lines); }))
                throw UiFailure{ UiWindowTitle(window) + " shows everything; there is nothing to scroll." };
        }
        task.Frames(2);
        task.result = CommandResult::Success("Scrolled.");
        return true;
    });
}

void Wheel(UiTask& task, const CommandArguments& arguments)
{
    const UiTarget target = Target(arguments);
    const int steps = arguments.Integer("by");
    if (steps == 0 || std::abs(steps) > 1000) throw UiFailure{ "--by is 1 to 1000 steps, or -1 to -1000.", UsageError };
    task.Take();
    task.Approach(target, Aim(arguments, "at"));
    task.Wheel(steps, Modifiers(arguments));
    task.Then([&task, steps, name = target.item.empty() ? target.window : target.item]
    {
        task.result = CommandResult::Success("Turned the wheel " + Counted(std::abs(steps), "step") + (steps > 0 ? " up" : " down") +
            " over " + name + ".");
        return true;
    });
}

void Expand(UiTask& task, const CommandArguments& arguments)
{
    UiTarget target = Target(arguments);
    target.tree = true;
    const bool open = !arguments.Flag("closed");
    BringForward(task, target.window);
    task.Then([&task, target, open]
    {
        const UiItem& item = task.Item(target);
        if (item.kind != UiItemKind::Tree) throw UiFailure{ DescribeUiItem(item) + " is not a header or tree node." };
        task.result = CommandResult::Success(DescribeUiItem(item));
        if (item.open == open) return true;
        UiAim aim;
        aim.arrow = true;
        task.Take();
        task.Approach(target, aim);
        task.Click();
        task.Look();
        task.Then([&task, target, open]
        {
            const UiItem& now = task.Item(target);
            if (now.open != open) throw UiFailure{ DescribeUiItem(now) + " did not change. Does it have anything in it?" };
            task.result = CommandResult::Success(DescribeUiItem(now));
            return true;
        });
        return true;
    });
}

// ---- Values ----------------------------------------------------------------
void Choose(UiTask& task, const UiTarget& target, const std::string& value)
{
    task.Approach(target);
    task.Click();
    task.Then([&task] { task.closePopups = true; return true; });
    task.Look();
    task.Then([&task, value]
    {
        if (task.ui.Snapshot().popups.empty()) throw UiFailure{ "The list did not open." };
        UiTarget entry;
        entry.window = "popup";
        entry.item = value;
        task.Item(entry);       // fails with what is there
        task.Approach(entry);
        task.Click();
        task.Then([&task] { task.closePopups = false; return true; });
        return true;
    });
}

void CheckValue(UiTask& task, const UiTarget& target, const std::string& value)
{
    task.Look();
    task.Then([&task, target, value]
    {
        const auto items = task.Items(target);
        // The change may have closed the window or replaced the widget.
        if (items.empty()) { task.result = CommandResult::Success("Set; it is no longer shown."); return true; }
        const UiItem& item = target.index > 0 && target.index <= static_cast<int>(items.size())
            ? *items[static_cast<size_t>(target.index - 1)] : *items.front();
        double wanted = 0., shown = 0.;
        // Some fields write words around theirs: "Strength 0.50".
        const size_t digits = std::min(item.value.find_first_of("-.0123456789"), item.value.size());
        const bool number = ReadNumber(value, wanted) && ReadNumber(item.value.substr(digits), shown);
        const bool same = item.value == value || value.find('\n') != std::string::npos ||
            (item.kind == UiItemKind::Combo && Lower(item.value) == Lower(value)) ||
            (number && std::abs(wanted - shown) <= std::max(.006, std::abs(wanted) * .001));
        if (!same)
            throw UiFailure{ UiItemName(item) + " now shows '" + item.value + "', not '" + value + "'. It may limit or round what it takes." };
        task.result = CommandResult::Success(DescribeUiItem(item), ToJson(item, task.ui.Snapshot()));
        return true;
    });
}

void Set(UiTask& task, const CommandArguments& arguments)
{
    const UiTarget target = Target(arguments);
    const std::string value = arguments.String("value");
    const bool enter = arguments.Flag("enter");
    task.Take();
    BringForward(task, target.window);
    task.Then([&task, target, value, enter]
    {
        // A vector or colour is several fields with one label.
        const auto items = task.Items(target);
        std::vector<std::string> parts;
        for (size_t begin = 0; begin <= value.size();)
        {
            const size_t end = std::min(value.find(',', begin), value.size());
            parts.push_back(value.substr(begin, end - begin));
            begin = end + 1;
        }
        if (target.index == 0 && items.size() > 1 && parts.size() == items.size() &&
            std::all_of(items.begin(), items.end(), [](const UiItem* item) { return item->kind == UiItemKind::Field; }))
        {
            for (size_t index = 0; index < parts.size(); ++index)
            {
                UiTarget part = target;
                part.index = static_cast<int>(index) + 1;
                task.Fill(part, parts[index], enter);
                CheckValue(task, part, parts[index]);
            }
            task.Then([&task, name = target.item, value]
            {
                task.result = CommandResult::Success(name + " = " + value);
                return true;
            });
            return true;
        }
        const UiItem& item = task.Item(target);
        bool on = false;
        switch (item.kind)
        {
        case UiItemKind::Checkbox:
        case UiItemKind::Radio:
            if (!ReadOnOff(value, on)) throw UiFailure{ DescribeUiItem(item) + " takes on or off.", UsageError };
            if (item.checked != on)
            {
                if (item.kind == UiItemKind::Radio && !on) throw UiFailure{ "Choose another option instead of turning this one off." };
                task.Approach(target);
                task.Click();
            }
            task.Look();
            task.Then([&task, target, on]
            {
                const UiItem& now = task.Item(target);
                if (now.checked != on) throw UiFailure{ DescribeUiItem(now) + " did not change." };
                task.result = CommandResult::Success(DescribeUiItem(now), ToJson(now, task.ui.Snapshot()));
                return true;
            });
            break;
        case UiItemKind::Combo:
            Choose(task, target, value);
            CheckValue(task, target, value);
            break;
        case UiItemKind::Field:
            task.Fill(target, value, enter);
            CheckValue(task, target, value);
            break;
        default:
            throw UiFailure{ DescribeUiItem(item) + " holds no value. 'engine ui click' clicks it." };
        }
        return true;
    });
}

void Type(UiTask& task, const CommandArguments& arguments)
{
    const std::string text = arguments.String("text");
    const bool enter = arguments.Flag("enter");
    task.Then([&task]
    {
        if (!task.ui.TypingInto())
            throw UiFailure{ "No text field has the keyboard. 'engine ui click' one first, or use 'engine ui set'." };
        return true;
    });
    task.Take();
    task.Text(text);
    if (enter) task.Press({ "Enter" });
    task.result = CommandResult::Success("Typed " + Counted(text.size(), "character") + ".");
}

void Key(UiTask& task, const CommandArguments& arguments)
{
    std::vector<std::vector<std::string>> presses;
    for (const std::string& typed : arguments.Strings("keys"))
    {
        EditorKeyBinding binding;
        std::string error;
        if (!EditorKeyBindings::ParseBinding(typed, binding, error)) throw UiFailure{ error, UsageError };
        std::vector<std::string> keys;
        if (binding.control) keys.push_back("Ctrl");
        if (binding.shift) keys.push_back("Shift");
        if (binding.alt) keys.push_back("Alt");
        if (!binding.key.empty()) keys.push_back(binding.key);
        if (keys.empty() || (!binding.key.empty() && !task.ui.IsKey(binding.key)))
            throw UiFailure{ "'" + typed + "' is not a key. Examples: Ctrl+S, F5, Escape, Enter, DownArrow.", UsageError };
        presses.push_back(std::move(keys));
    }
    const std::string window = arguments.String("window");
    task.Take();
    task.Look();
    if (!window.empty())
    {
        task.Then([&task, window] { task.ui.FocusWindow(task.Window(window).name); task.Frames(2); return true; });
        task.Look();
    }
    task.RememberWindows();
    for (const auto& keys : presses) task.Press(keys);
    task.Frames(1);
    task.ReportWindows("Pressed " + Joined(arguments.Strings("keys")) + ".");
}

// ---- Menus -----------------------------------------------------------------
void OpenMenu(UiTask& task, const std::string& window, std::vector<std::string> path, bool first)
{
    UiTarget target;
    target.window = window;
    target.item = path.front();
    path.erase(path.begin());
    task.Look();
    task.Then([&task, target, path, first]
    {
        const UiItem& item = task.Item(target);
        const bool menu = item.kind == UiItemKind::Menu;
        if (!path.empty() && !menu) throw UiFailure{ DescribeUiItem(item) + " has no entries below it." };
        if (!menu || !item.open)
        {
            task.Approach(target);
            if (first) task.RememberWindows();
            task.Click();
        }
        // An entry closes its menu itself, and may open a dialog that has to stay.
        task.Then([&task, menu] { task.closePopups = menu; return true; });
        if (!path.empty()) OpenMenu(task, "popup", path, false);
        else if (!menu) task.ReportWindows("Chose " + target.item + ".");
        else
        {
            task.Look();
            task.Then([&task]
            {
                JsonValue items = JsonValue::MakeArray();
                const std::string text = task.Listing(task.Window("popup"), 1000, items);
                JsonValue data = JsonValue::MakeObject();
                data.Set("items", std::move(items));
                task.result = CommandResult::Success(text, std::move(data));
                return true;
            });
        }
        return true;
    });
}

void Menu(UiTask& task, const CommandArguments& arguments)
{
    const std::vector<std::string> path = arguments.Strings("path");
    if (path.empty()) throw UiFailure{ "Name the menu: ui menu File Save.", UsageError };
    if (arguments.Flag("popup") && arguments.Has("window")) throw UiFailure{ "Give --popup or --window, not both.", UsageError };
    const std::string window = arguments.Flag("popup") ? "popup" : arguments.String("window", "menubar");
    task.Take();
    task.Look();
    if (window != "popup")
        task.Then([&task]
        {
            if (task.ui.Snapshot().popups.empty()) return true;
            // With one open, the pointer alone opens the next, and a click closes it.
            task.ui.ClosePopups();
            task.Frames(2);
            return true;
        });
    OpenMenu(task, window, path, true);
}

// ---- Waiting ---------------------------------------------------------------
void Wait(UiTask& task, const CommandArguments& arguments)
{
    const UiTarget target = Target(arguments);
    const bool gone = arguments.Flag("gone"), enabled = arguments.Flag("enabled");
    const std::string text = Lower(arguments.String("text"));
    const double seconds = arguments.Number("seconds", 30.);
    if (seconds <= 0.) throw UiFailure{ "--seconds must be above 0.", UsageError };
    if ((enabled || !text.empty()) && target.item.empty()) throw UiFailure{ "--enabled and --text need a widget.", UsageError };
    struct State { uint64_t serial = 0; bool asked = false; Clock::time_point looked{}; };
    task.Then([&task, target, gone, enabled, text, seconds, state = State{}]() mutable
    {
        task.stepLimit = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
        const UiSnapshot& snapshot = task.ui.Snapshot();
        if (!state.asked)
        {
            if (Clock::now() - state.looked < LookPause) return false;
            state = { snapshot.serial, true, Clock::now() };
            task.ui.Record();
            return false;
        }
        if (snapshot.serial == state.serial) return false;
        state.asked = false;
        std::string ignored, seen;
        bool there = FindUiWindow(snapshot, target.window, ignored) != nullptr;
        if (there && !target.item.empty())
        {
            const auto items = task.Items(target, true);
            there = std::any_of(items.begin(), items.end(), [&](const UiItem* item)
            {
                seen = DescribeUiItem(*item);
                return (!enabled || item->enabled) &&
                    (text.empty() || Lower(item->label + "\n" + item->value).find(text) != std::string::npos);
            });
        }
        if (there != gone)
        {
            task.result = CommandResult::Success(gone ? "Gone." : seen.empty() ? target.window + " is there." : seen);
            return true;
        }
        task.stuck = (target.item.empty() ? target.window : target.item + " in " + target.window) +
            (gone ? " is still there" : " did not get there") + " after " + NumberText(seconds) + " s." +
            (seen.empty() ? "" : " Now: " + seen);
        return false;
    });
}

// ---- Screenshots -----------------------------------------------------------
// The picture of an operating system window, also when others cover it.
bool ReadWindow(HWND handle, std::vector<uint8_t>& rgba, int& width, int& height)
{
    RECT client{};
    if (!GetClientRect(handle, &client)) return false;
    width = client.right;
    height = client.bottom;
    if (width <= 0 || height <= 0) return false;
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;      // top row first
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* pixels = nullptr;
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    bool read = false;
    if (bitmap && memory)
    {
        HGDIOBJ previous = SelectObject(memory, bitmap);
        constexpr UINT renderFullContent = 2;       // PW_RENDERFULLCONTENT: what DirectX and Vulkan presented
        read = PrintWindow(handle, memory, PW_CLIENTONLY | renderFullContent) != 0;
        GdiFlush();
        if (read)
        {
            const auto* source = static_cast<const uint8_t*>(pixels);
            rgba.resize(static_cast<size_t>(width) * height * 4u);
            for (size_t pixel = 0; pixel < rgba.size(); pixel += 4)
            {
                rgba[pixel] = source[pixel + 2];
                rgba[pixel + 1] = source[pixel + 1];
                rgba[pixel + 2] = source[pixel];
                rgba[pixel + 3] = 255;
            }
        }
        SelectObject(memory, previous);
    }
    if (bitmap) DeleteObject(bitmap);
    if (memory) DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return read;
}

void Screenshot(UiTask& task, const CommandArguments& arguments)
{
    const std::string name = arguments.String("window");
    fs::path path = arguments.Has("path")
        ? fs::path(task.context.ResolvePath(arguments.String("path"), arguments.callerDirectory))
        : fs::path(".local") / "captures" / "ui.png";
    if (path.extension().empty()) path += ".png";
    if (path.extension() != ".png") throw UiFailure{ "Screenshots are .png files.", UsageError };
    std::error_code ignored;
    if (arguments.Has("path") && fs::exists(path, ignored) && !arguments.Flag("yes"))
        throw UiFailure{ path.generic_string() + " already exists. Add --yes to replace it.", UsageError };
    if (name.empty()) task.Look();
    else BringForward(task, name);
    if (!arguments.Flag("pointer")) task.Then([&task] { task.HidePointer(); return true; });
    // What was drawn last still has to reach the screen.
    task.Frames(3);
    task.Then([&task, name, path, tries = 0, asked = false, waited = 0]() mutable
    {
        HWND handle = static_cast<HWND>(task.context.window.GetHWND());
        UiRect part;
        if (!name.empty())
        {
            const UiWindow& window = task.Window(name);
            if (window.nativeWindow) handle = static_cast<HWND>(window.nativeWindow);
            part = { window.rect.left - window.viewport.left, window.rect.top - window.viewport.top,
                window.rect.right - window.viewport.left, window.rect.bottom - window.viewport.top };
        }
        std::vector<uint8_t> whole, picture;
        int width = 0, height = 0;
        // The renderer's own copy where it has one: Windows has none of a covered Vulkan window.
        auto* renderer = task.context.state.GetRenderer();
        if (!asked)
        {
            asked = true;
            waited = renderer && renderer->RequestWindowPicture(handle) ? 0 : 60;
        }
        uint32_t copiedWidth = 0, copiedHeight = 0;
        if (waited < 60 && renderer->TakeWindowPicture(whole, copiedWidth, copiedHeight))
        {
            width = static_cast<int>(copiedWidth);
            height = static_cast<int>(copiedHeight);
        }
        else if (waited < 60 && ++waited < 60) return false;
        else if (!ReadWindow(handle, whole, width, height)) throw UiFailure{ "Windows did not give a picture of the window." };
        if (name.empty()) part = { 0.f, 0.f, static_cast<float>(width), static_cast<float>(height) };
        const int left = std::clamp(static_cast<int>(part.left), 0, width), right = std::clamp(static_cast<int>(part.right), left, width);
        const int top = std::clamp(static_cast<int>(part.top), 0, height), bottom = std::clamp(static_cast<int>(part.bottom), top, height);
        if (left == right || top == bottom) throw UiFailure{ name + " is outside its operating system window." };
        picture.reserve(static_cast<size_t>(right - left) * (bottom - top) * 4u);
        for (int row = top; row < bottom; ++row)
        {
            const auto begin = whole.begin() + (static_cast<std::ptrdiff_t>(row) * width + left) * 4;
            picture.insert(picture.end(), begin, begin + static_cast<std::ptrdiff_t>(right - left) * 4);
        }
        // Windows now and then gives a window's bare background instead of what was presented: look again.
        const bool empty = std::equal(picture.begin() + 4, picture.end(), picture.begin());
        if (empty && ++tries < 30) { asked = false; return false; }
        if (auto* console = task.context.state.GetConsole(); console && tries > 0)
            console->AddLog(empty ? ConsoleView::Level::Warning : ConsoleView::Level::Info,
                empty ? "[UI] The picture is one single colour, also after " + std::to_string(tries) + " tries: " + path.generic_string()
                    : "[UI] The first picture was one single colour, number " + std::to_string(tries + 1) + " was not.");
        std::error_code failed;
        if (path.has_parent_path()) fs::create_directories(path.parent_path(), failed);
        std::string error;
        if (!Paint::SavePng(path, static_cast<uint32_t>(right - left), static_cast<uint32_t>(bottom - top), picture, error))
            throw UiFailure{ "Could not write " + path.generic_string() + ": " + error };
        const std::string file = fs::absolute(path, failed).lexically_normal().string();
        const std::string text = file + "  (" + std::to_string(right - left) + "x" + std::to_string(bottom - top) + ")";
        if (auto* console = task.context.state.GetConsole()) console->AddLog("[UI] Saved " + text);
        JsonValue data = JsonValue::MakeObject();
        data.Set("path", JsonValue(file));
        data.Set("width", JsonValue(right - left));
        data.Set("height", JsonValue(bottom - top));
        task.result = CommandResult::Success("Saved " + text, std::move(data));
        return true;
    });
}
}

void RegisterUiCommands()
{
    CommandArgument optionalItem = ItemArgument;
    optionalItem.required = false;
    const std::vector<CommandArgument> held{
        { "ctrl", ArgumentType::Boolean, "with Ctrl held" },
        { "shift", ArgumentType::Boolean, "with Shift held" },
        { "alt", ArgumentType::Boolean, "with Alt held" } };

    Command command;
    command.name = "ui.windows";
    command.help = "Lists the open panels, tool windows, popups and menus, front to back. Prefer a command that does the work itself where there is one.";
    command.aliases = { "ui" };
    command.examples = { "ui windows" };
    RegisterUiCommand(command, Windows);

    command = {};
    command.name = "ui.tree";
    command.help = "Lists the widgets and text of a window, also what is scrolled out of view. Rows of the Hierarchy only where they show.";
    command.arguments = { WindowArgument, { "limit", ArgumentType::Integer, "lines to print (default 200)" } };
    command.examples = { "ui tree Properties", "ui tree popup" };
    RegisterUiCommand(command, Tree);

    command = {};
    command.name = "ui.find";
    command.help = "Finds widgets and text by a part of their label, tooltip or value.";
    command.arguments = { { "text", ArgumentType::String, "the part to look for", true, true },
        { "window", ArgumentType::String, "only in this window" } };
    command.examples = { "ui find union", "ui find \"cast shadow\" --window Properties" };
    RegisterUiCommand(command, Find);

    command = {};
    command.name = "ui.get";
    command.help = "Prints one widget: its value, and whether it is on, open or disabled.";
    command.arguments = { WindowArgument, ItemArgument, UnderArgument, IndexArgument };
    command.examples = { "ui get \"Mesh boolean\" Operation" };
    RegisterUiCommand(command, Get);

    command = {};
    command.name = "ui.click";
    command.help = "Clicks a widget as the mouse would, after bringing it into view. The real cursor stays where it is.";
    command.arguments = { WindowArgument, optionalItem,
        { "right", ArgumentType::Boolean, "with the right button" },
        { "double", ArgumentType::Boolean, "twice" },
        { "at", ArgumentType::String, "where in it, as shares: 0.5,0.5 is the middle; without a widget, in the window" },
        UnderArgument, IndexArgument };
    command.arguments.insert(command.arguments.end(), held.begin(), held.end());
    command.examples = { "ui click \"Mesh boolean\" Apply", "ui click Hierarchy Cube --right", "ui click Scene --at 0.5,0.5" };
    command.changesData = true;
    RegisterUiCommand(command, ClickItem);

    command = {};
    command.name = "ui.set";
    command.help = "Sets a field, checkbox, radio button or drop-down, and checks that it shows the value.";
    command.arguments = { WindowArgument, ItemArgument,
        { "value", ArgumentType::String, "text, a number, on or off, an entry of the list; 1,2,3 for a vector", true, true },
        { "enter", ArgumentType::Boolean, "finish a text field with Enter" }, UnderArgument, IndexArgument };
    command.examples = { "ui set \"Mesh boolean\" Operation Union", "ui set Properties Position 0,2,0" };
    command.changesData = true;
    RegisterUiCommand(command, Set);

    command = {};
    command.name = "ui.type";
    command.help = "Types into the text field that has the keyboard. 'ui set' finds the field and replaces its text.";
    command.arguments = { { "text", ArgumentType::String, "the text", true, true },
        { "enter", ArgumentType::Boolean, "press Enter afterwards" } };
    command.examples = { "ui type \"engine help\" --enter" };
    command.changesData = true;
    RegisterUiCommand(command, Type);

    command = {};
    command.name = "ui.key";
    command.help = "Presses keys in the editor, one after the other. For the game, use 'play step --keys'.";
    command.arguments = { { "keys", ArgumentType::String, "such as Ctrl+Z, F5, Escape, DownArrow", true, true, true },
        { "window", ArgumentType::String, "focus this window first" } };
    command.examples = { "ui key Ctrl+Z", "ui key DownArrow DownArrow Enter --window Hierarchy" };
    command.changesData = true;
    RegisterUiCommand(command, Key);

    command = {};
    command.name = "ui.expand";
    command.help = "Opens a header or tree node, or closes it.";
    command.arguments = { WindowArgument, ItemArgument, { "closed", ArgumentType::Boolean, "close it" }, UnderArgument, IndexArgument };
    command.examples = { "ui expand Properties Transform", "ui expand Hierarchy Lights --closed" };
    RegisterUiCommand(command, Expand);

    command = {};
    command.name = "ui.menu";
    command.help = "Chooses a menu entry. With only a menu's name, lists its entries.";
    command.arguments = { { "path", ArgumentType::String, "the menu, submenus and the entry", true, true, true },
        { "popup", ArgumentType::Boolean, "in the context menu that is open" },
        { "window", ArgumentType::String, "in this window's menu bar" } };
    command.examples = { "ui menu Tools", "ui menu Tools \"Mesh boolean...\"", "ui menu --popup Rename" };
    command.changesData = true;
    RegisterUiCommand(command, Menu);

    command = {};
    command.name = "ui.drag";
    command.help = "Drags a widget onto another one, or by a distance. To reorder objects, use 'object move'.";
    command.arguments = { WindowArgument, optionalItem,
        { "to", ArgumentType::String, "the widget to drop it on" },
        { "to-window", ArgumentType::String, "the window that one is in (default: the same)" },
        { "by", ArgumentType::String, "pixels to the right and down: 40,0" },
        { "at", ArgumentType::String, "where to take hold of it, as shares" },
        { "drop", ArgumentType::String, "where to let go on the other one, as shares: 0.5,0.1 is near its top" },
        UnderArgument, IndexArgument };
    command.arguments.insert(command.arguments.end(), held.begin(), held.end());
    command.examples = { "ui drag Assets wood.material --to-window Properties --to Material", "ui drag Properties Range --by 40,0" };
    command.changesData = true;
    RegisterUiCommand(command, Drag);

    command = {};
    command.name = "ui.scroll";
    command.help = "Scrolls a window to a widget, to an end, or by lines.";
    command.arguments = { WindowArgument, optionalItem,
        { "to", ArgumentType::String, "an end", false, false, false, { "top", "bottom" } },
        { "by", ArgumentType::Number, "lines; negative goes up" }, UnderArgument, IndexArgument };
    command.examples = { "ui scroll Hierarchy --by 20", "ui scroll Console --to bottom" };
    RegisterUiCommand(command, Scroll);

    command = {};
    command.name = "ui.wheel";
    command.help = "Turns the mouse wheel over a window or widget, one step a frame. The Scene View is titled by its scene file. To reach something in a list, use 'ui scroll'.";
    command.arguments = { WindowArgument, optionalItem,
        { "by", ArgumentType::Integer, "steps; positive is away from you, which zooms in and scrolls up", true },
        { "at", ArgumentType::String, "where in it, as shares: 0.5,0.5 is the middle" }, UnderArgument, IndexArgument };
    command.arguments.insert(command.arguments.end(), held.begin(), held.end());
    command.examples = { "ui wheel landscape_demo.scene --by 5", "ui wheel landscape_demo.scene --by 20 --alt" };
    command.changesData = true;
    RegisterUiCommand(command, Wheel);

    command = {};
    command.name = "ui.wait";
    command.help = "Waits until a window or widget is there, usable, gone, or shows a text.";
    command.arguments = { WindowArgument, optionalItem,
        { "gone", ArgumentType::Boolean, "until it is no longer there" },
        { "enabled", ArgumentType::Boolean, "until it can be used" },
        { "text", ArgumentType::String, "until its label or value contains this" },
        { "seconds", ArgumentType::Number, "how long to wait at most (default 30; then exit code 4)" }, UnderArgument, IndexArgument };
    command.examples = { "ui wait \"Mesh boolean\"", "ui wait Optimize Apply --enabled --seconds 120" };
    RegisterUiCommand(command, Wait);

    command = {};
    command.name = "ui.screenshot";
    command.help = "Saves the editor's window, or one panel of it, as a PNG. 'capture scene' saves only the rendered view.";
    command.arguments = { { "window", ArgumentType::String, "a panel or tool window (default: the whole editor)", false, true },
        { "path", ArgumentType::Path, "the .png to write (default: .local/captures/ui.png, replaced each time)", false, true },
        { "pointer", ArgumentType::Boolean, "keep the red dot of the last mouse command in the picture" },
        { "yes", ArgumentType::Boolean, "replace an existing file" } };
    command.aliases = { "screenshot" };
    command.examples = { "ui screenshot", "ui screenshot Properties properties.png --yes" };
    RegisterUiCommand(command, Screenshot);
}
}
