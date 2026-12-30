#pragma once

#include "Core/Window.h"
#include "Editor/Commands/CommandPointer.h"
#include "Editor/Commands/EditorCommandContext.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Commands/UiQuery.h"
#include "Editor/Core/View/Views/PreferencesView.h"
#include "Editor/State/EditorState.h"
#include "Editor/UI/IUiAutomation.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The frames behind one 'ui' or 'layout' command. Only their files include this.
namespace Engine::Editor
{
struct UiFailure { std::string message; int exitCode = Engine::Commands::Failed; };

struct UiTarget
{
    std::string window, item, under;
    int index = 0;      // which of several that fit, from 1; 0: there must be one
    bool tree = false;  // of a Hierarchy row, the node with the arrow instead of the name
};

struct UiAim
{
    float across = .5f, down = .5f;     // within the widget or window
    bool exact = false;                 // given by the caller
    bool arrow = false;                 // of a tree node
    bool pointer = true;                // false: only bring it into view
};

inline Engine::Commands::JsonValue ToJson(const UiRect& rect)
{
    Engine::Commands::JsonValue value = Engine::Commands::JsonValue::MakeArray();
    for (const float edge : { rect.left, rect.top, rect.right, rect.bottom }) value.Push(Engine::Commands::JsonValue(static_cast<int>(edge)));
    return value;
}

inline Engine::Commands::JsonValue ToJson(const UiItem& item, const UiSnapshot& snapshot)
{
    Engine::Commands::JsonValue value = Engine::Commands::JsonValue::MakeObject();
    value.Set("kind", Engine::Commands::JsonValue(UiItemKindName(item.kind)));
    value.Set("label", Engine::Commands::JsonValue(item.label));
    if (!item.tooltip.empty()) value.Set("tooltip", Engine::Commands::JsonValue(item.tooltip));
    if (item.kind == UiItemKind::Field || item.kind == UiItemKind::Combo) value.Set("value", Engine::Commands::JsonValue(item.value));
    if (item.kind == UiItemKind::Checkbox || item.kind == UiItemKind::Radio || item.kind == UiItemKind::MenuItem)
        value.Set("checked", Engine::Commands::JsonValue(item.checked));
    if (item.kind == UiItemKind::Tree || item.kind == UiItemKind::Menu) value.Set("open", Engine::Commands::JsonValue(item.open));
    value.Set("enabled", Engine::Commands::JsonValue(item.enabled));
    value.Set("window", Engine::Commands::JsonValue(snapshot.windows[static_cast<size_t>(item.window)].name));
    if (item.id)
    {
        char id[16];
        std::snprintf(id, sizeof(id), "#%08x", item.id);
        value.Set("id", Engine::Commands::JsonValue(id));
    }
    value.Set("rect", ToJson(item.rect));
    return value;
}

// One command over several frames: a list of steps, each called every frame
// until it says it is done. A step may add steps, which run right after it, and
// throws UiFailure to end the command. Input goes back to the user at the end,
// also when the caller goes away.
class UiTask
{
public:
    using Clock = std::chrono::steady_clock;
    using Step = std::function<bool()>;     // true: done
    static constexpr auto StepLimit = std::chrono::seconds(20);
    // Two clicks closer than this are a double click to the UI (0.3 s).
    static constexpr auto ClickPause = std::chrono::milliseconds(350);

    explicit UiTask(EditorCommandContext& editor) : context(editor), ui(*editor.ui) {}
    UiTask(const UiTask&) = delete;
    UiTask& operator=(const UiTask&) = delete;
    ~UiTask()
    {
        // A press that a failure cut short ends for the red dot too.
        if (std::exchange(m_pressed, false)) ShowPointer();
        if (m_hiddenPointer && !context.state.GetCommandPointer().IsVisible())
            context.state.GetCommandPointer() = *m_hiddenPointer;
        if (s_inputOwner == this)
        {
            s_inputOwner = nullptr;
            ui.ReturnInput();
        }
        if (closePopups) ui.ClosePopups();
    }

    EditorCommandContext& context;
    IUiAutomation& ui;
    bool closePopups = false;       // a menu or list it opened is still there
    Engine::Commands::CommandResult result = Engine::Commands::CommandResult::Success("Done.");

    void Then(Step step)
    {
        if (m_inStep) m_added.push_back(std::move(step));
        else m_steps.push_back(std::move(step));
    }

    std::optional<Engine::Commands::CommandResult> Update()
    {
        try
        {
            if (m_pressed) ShowPointer();
            while (!m_steps.empty())
            {
                if (m_stepBegin == Clock::time_point{}) m_stepBegin = Clock::now();
                m_inStep = true;
                const bool done = m_steps.front()();
                m_inStep = false;
                if (!done)
                {
                    if (Clock::now() - m_stepBegin < stepLimit) return std::nullopt;
                    throw UiFailure{ stuck.empty() ? "The editor's window was not drawn. Is it minimized?" : stuck, Engine::Commands::TimedOut };
                }
                m_steps.pop_front();
                m_steps.insert(m_steps.begin(), std::make_move_iterator(m_added.begin()), std::make_move_iterator(m_added.end()));
                m_added.clear();
                m_stepBegin = {};
                stepLimit = StepLimit;
                stuck.clear();
            }
        }
        catch (const UiFailure& failure) { return Engine::Commands::CommandResult::Failure(failure.message, failure.exitCode); }
        catch (const std::exception& exception) { return Engine::Commands::CommandResult::Failure(exception.what()); }
        return std::move(result);
    }

    // ---- Steps ----
    void Frames(int count) { Then([left = count]() mutable { return left-- <= 0; }); }

    void Look()
    {
        Then([this, asked = false, serial = uint64_t{}]() mutable
        {
            if (!asked)
            {
                serial = ui.Snapshot().serial;
                ui.Record();
                asked = true;
                return false;
            }
            return ui.Snapshot().serial != serial;
        });
    }

    void Take()
    {
        Then([this]
        {
            stuck = "Somebody is using the mouse or keyboard in the editor, or another 'ui' command is. Try again.";
            if (s_inputOwner && s_inputOwner != this) return false;
            if (!ui.TakeInput()) return false;
            s_inputOwner = this;
            return true;
        });
    }

    // Brings a widget, or a whole window, to the front and into view, and puts
    // the pointer on it.
    void Approach(UiTarget target, UiAim aim = {}, int attempt = 0)
    {
        Look();
        Then([this, target, aim, attempt]
        {
            const UiWindow& window = Window(target.window);
            if (attempt == 0 && window.kind == UiWindowKind::Window && !(window.front && window.focused))
            {
                ui.FocusWindow(window.name);
                Frames(2);
                Approach(target, aim, 1);
                return true;
            }
            if (!window.front) throw UiFailure{ UiWindowTitle(window) + " did not come to the front." };
            UiRect rect = window.rect;
            if (!target.item.empty())
            {
                const UiItem& item = Item(target);
                if (!item.enabled) throw UiFailure{ DescribeUiItem(item) + " cannot be used now." };
                rect = item.rect;
                if (aim.arrow) rect.right = rect.left + (rect.bottom - rect.top);
                UiRect seen{ std::max(rect.left, item.clip.left), std::max(rect.top, item.clip.top),
                    std::min(rect.right, item.clip.right), std::min(rect.bottom, item.clip.bottom) };
                const float height = std::min(rect.bottom - rect.top, item.clip.bottom - item.clip.top);
                const bool visible = !seen.IsEmpty() && seen.bottom - seen.top >= height * .5f;
                if (!visible || (aim.exact && !item.clip.Contains(Across(rect, aim), Down(rect, aim))))
                {
                    if (attempt >= 4) throw UiFailure{ DescribeUiItem(item) + " could not be scrolled into view." };
                    ui.ScrollTo(item);
                    Frames(2);
                    Approach(target, aim, std::max(attempt, 1) + 1);
                    return true;
                }
                if (!aim.exact) rect = seen;
            }
            if (!aim.pointer) return true;
            MoveTo(Across(rect, aim), Down(rect, aim), window.viewportId);
            Frames(2);
            Then([this, name = window.name]
            {
                const std::string under = ui.WindowUnderPointer();
                if (under == name) return true;
                const UiSnapshot& snapshot = ui.Snapshot();
                const std::string popup = snapshot.popups.empty() ? std::string()
                    : UiWindowTitle(snapshot.windows[static_cast<size_t>(snapshot.popups.back())]);
                throw UiFailure{ VisibleLabel(name) + (!under.empty() ? " is covered by " + under + " there."
                    : !popup.empty() ? " cannot be reached while " + popup + " is open ('ui popup')."
                    : " does not react to the mouse there.") };
            });
            return true;
        });
    }

    // The only way input leaves a command. Where it uses the mouse, the shared
    // red dot shows it (CommandPointer).
    void Send(UiInput input)
    {
        const bool mouse = input.hasPosition || input.button >= 0 || input.wheel != 0.f;
        if (input.hasPosition)
        {
            pointerX = input.x;
            pointerY = input.y;
            pointerViewport = input.viewportId;
        }
        if (input.button >= 0) m_pressed = input.down;
        if (mouse) ShowPointer();
        ui.Send(std::move(input));
    }

    // Takes the dot out of the picture until the command ends.
    void HidePointer()
    {
        m_hiddenPointer = context.state.GetCommandPointer();
        context.state.GetCommandPointer() = {};
    }

    void MoveTo(float x, float y, uint32_t viewport)
    {
        UiInput input;
        input.hasPosition = true;
        input.x = x;
        input.y = y;
        input.viewportId = viewport;
        Send(std::move(input));
    }

    void Button(int button, bool down)
    {
        Then([this, button, down]
        {
            UiInput input;
            input.button = button;
            input.down = down;
            Send(std::move(input));
            if (!down) s_lastRelease = Clock::now();
            return true;
        });
        Frames(1);
    }

    void Keys(std::vector<std::pair<std::string, bool>> keys)
    {
        if (keys.empty()) return;
        Then([this, keys = std::move(keys)]
        {
            UiInput input;
            input.keys = keys;
            Send(std::move(input));
            return true;
        });
        Frames(1);
    }

    void Press(const std::vector<std::string>& keys)
    {
        std::vector<std::pair<std::string, bool>> down, up;
        for (const std::string& key : keys) down.push_back({ key, true });
        for (auto key = keys.rbegin(); key != keys.rend(); ++key) up.push_back({ *key, false });
        Keys(std::move(down));
        Keys(std::move(up));
    }

    void Click(int button = 0, bool twice = false, const std::vector<std::string>& modifiers = {})
    {
        Then([] { return Clock::now() - s_lastRelease >= ClickPause; });
        std::vector<std::pair<std::string, bool>> down, up;
        for (const std::string& key : modifiers) { down.push_back({ key, true }); up.push_back({ key, false }); }
        Keys(std::move(down));
        for (int count = 0; count < (twice ? 2 : 1); ++count)
        {
            Button(button, true);
            Button(button, false);
        }
        Keys(std::move(up));
        Frames(2);
    }

    // One step a frame, as a wheel turned by hand gives them. Positive is away from the user.
    void Wheel(int steps, const std::vector<std::string>& modifiers = {})
    {
        std::vector<std::pair<std::string, bool>> down, up;
        for (const std::string& key : modifiers) { down.push_back({ key, true }); up.push_back({ key, false }); }
        Keys(std::move(down));
        for (int step = 0; step < std::abs(steps); ++step)
        {
            Then([this, steps]
            {
                UiInput input;
                input.wheel = steps > 0 ? 1.f : -1.f;
                Send(std::move(input));
                return true;
            });
            Frames(1);
        }
        Keys(std::move(up));
        Frames(2);
    }

    void Text(const std::string& text)
    {
        Then([this, text]
        {
            UiInput input;
            input.text = text;
            Send(std::move(input));
            return true;
        });
        Frames(2);
    }

    // Replaces what a text, number or drag field holds.
    void Fill(const UiTarget& target, const std::string& value, bool enter)
    {
        UiAim aim;
        aim.pointer = false;
        Approach(target, aim);
        Then([this, target, value, enter]
        {
            const UiItem& item = Item(target);
            ui.StartTyping(item);
            Frames(1);
            Then([this, id = item.id, name = UiItemName(item)]
            {
                stuck = name + " does not take text. Is it read-only?";
                stepLimit = std::chrono::seconds(2);
                return ui.TypingInto() == id;
            });
            Press({ "Ctrl", "A" });
            if (value.empty()) Press({ "Delete" });
            else Text(value);
            Then([this, enter]
            {
                // A slider's text field only takes its value with Enter.
                if (enter || ui.IsTypingNumber()) Press({ "Enter" });
                else ui.StopTyping();
                Frames(2);
                return true;
            });
            return true;
        });
    }

    // ---- Reading the last look ----
    const UiWindow& Window(const std::string& typed) const
    {
        std::string error;
        const UiWindow* window = FindUiWindow(ui.Snapshot(), typed, error);
        if (!window) throw UiFailure{ error };
        return *window;
    }

    std::vector<const UiItem*> Items(const UiTarget& target, bool texts = false) const
    {
        auto items = FindUiItems(ui.Snapshot(), Window(target.window), target.item, target.under,
            [this](const std::string& label, uint32_t parent) { return ui.HashLabel(label, parent); }, texts);
        // A row of the Hierarchy is a tree node with a button of the same name on it.
        const auto all = items;
        items.erase(std::remove_if(items.begin(), items.end(), [&](const UiItem* item)
        {
            const bool node = item->kind == UiItemKind::Tree;
            return node != target.tree && std::any_of(all.begin(), all.end(), [&](const UiItem* other)
            {
                return (other->kind == UiItemKind::Tree) != node && other->label == item->label &&
                    other->rect.top < item->rect.bottom && item->rect.top < other->rect.bottom;
            });
        }), items.end());
        return items;
    }

    const UiItem& Item(const UiTarget& target, bool texts = false) const
    {
        const auto items = Items(target, texts);
        const UiWindow& window = Window(target.window);
        const std::string title = UiWindowTitle(window);
        if (items.empty())
        {
            std::vector<std::string> names;
            const int index = static_cast<int>(&window - ui.Snapshot().windows.data());
            for (const UiItem& item : ui.Snapshot().items)
                if (item.window == index && item.kind != UiItemKind::Text && !UiItemName(item).empty())
                    names.push_back(UiItemName(item));
            if (window.kind == UiWindowKind::Popup || window.kind == UiWindowKind::Menu)
                throw UiFailure{ "There is no '" + target.item + "' to choose. There is: " + Joined(names) + "." };
            throw UiFailure{ title + " has no '" + target.item + "'" +
                (target.under.empty() ? "" : " under '" + target.under + "'") + ". 'engine ui tree \"" + title +
                "\"' lists what it shows; closed sections open with 'engine ui expand'." + Similar(names, target.item) };
        }
        if (target.index > static_cast<int>(items.size()))
            throw UiFailure{ "There are only " + std::to_string(items.size()) + " of '" + target.item + "' in " + title + "." };
        if (target.index > 0) return *items[static_cast<size_t>(target.index - 1)];
        if (items.size() == 1) return *items.front();
        std::string text = Counted(items.size(), "widget") + " in " + title + " fit '" + target.item +
            "'. Add --index, or --under with the header above it:";
        for (size_t index = 0; index < std::min<size_t>(items.size(), 20); ++index)
            text += "\n  " + std::to_string(index + 1) + "  " + DescribeUiItem(*items[index]) + Above(*items[index]);
        throw UiFailure{ text };
    }

    // "  under Transform": the header an item is below.
    std::string Above(const UiItem& item) const
    {
        const UiItem* header = nullptr;
        for (const UiItem& other : ui.Snapshot().items)
        {
            if (&other == &item) break;
            if (other.window == item.window && other.kind == UiItemKind::Tree && other.path.size() <= item.path.size()) header = &other;
        }
        return header ? "  under " + UiItemName(*header) : std::string();
    }

    // Windows that came or went since `before`, for the answer.
    std::vector<std::string> WindowNames() const
    {
        std::vector<std::string> names;
        for (const UiWindow& window : ui.Snapshot().windows)
            if (window.kind != UiWindowKind::DockHost && window.kind != UiWindowKind::Tooltip) names.push_back(window.name);
        return names;
    }
    void RememberWindows() { Then([this] { m_before = WindowNames(); return true; }); }
    void ReportWindows(const std::string& done)
    {
        Look();
        Then([this, done]
        {
            const auto after = WindowNames();
            Engine::Commands::JsonValue opened = Engine::Commands::JsonValue::MakeArray(), closed = Engine::Commands::JsonValue::MakeArray();
            std::string text = done;
            const auto list = [&](const std::vector<std::string>& from, const std::vector<std::string>& in, const char* word, Engine::Commands::JsonValue& data)
            {
                for (const std::string& name : from)
                {
                    if (std::find(in.begin(), in.end(), name) != in.end()) continue;
                    const std::string title = VisibleLabel(name).empty() ? "a popup ('ui tree popup')" : VisibleLabel(name);
                    text += std::string("\n") + word + " " + title + ".";
                    data.Push(Engine::Commands::JsonValue(name));
                }
            };
            list(after, m_before, "Opened", opened);
            list(m_before, after, "Closed", closed);
            Engine::Commands::JsonValue data = Engine::Commands::JsonValue::MakeObject();
            data.Set("opened", std::move(opened));
            data.Set("closed", std::move(closed));
            result = Engine::Commands::CommandResult::Success(text, std::move(data));
            return true;
        });
    }

    std::string Listing(const UiWindow& window, size_t limit, Engine::Commands::JsonValue& data) const
    {
        const UiSnapshot& snapshot = ui.Snapshot();
        const int index = static_cast<int>(&window - snapshot.windows.data());
        size_t shallow = SIZE_MAX, count = 0;
        for (const UiItem& item : snapshot.items)
            if (item.window == index && item.kind != UiItemKind::Text) shallow = std::min(shallow, item.path.size());
        std::string text;
        size_t depth = 0;
        for (const UiItem& item : snapshot.items)
        {
            if (item.window != index) continue;
            if (++count > limit) continue;
            if (item.kind != UiItemKind::Text) depth = std::min<size_t>(item.path.size() - shallow, 12);
            text += (text.empty() ? "" : "\n") + std::string(depth * 2, ' ') + DescribeUiItem(item);
            data.Push(ToJson(item, snapshot));
        }
        if (count > limit) text += "\n... " + std::to_string(count - limit) + " more: --limit " + std::to_string(count);
        return text.empty() ? "It shows no widgets." : text;
    }

    std::chrono::steady_clock::duration stepLimit = StepLimit;  // of the current step
    std::string stuck;                                          // why it may take too long
    float pointerX = 0.f, pointerY = 0.f;
    uint32_t pointerViewport = 0;

private:
    void ShowPointer()
    {
        const PreferencesView* preferences = context.state.GetPreferences();
        if (preferences && !preferences->GetSettings().commandPointer) return;
        context.state.GetCommandPointer().Update({ pointerX, pointerY }, m_pressed);
    }

    static float Across(const UiRect& rect, const UiAim& aim) { return rect.left + (rect.right - rect.left) * aim.across; }
    static float Down(const UiRect& rect, const UiAim& aim) { return rect.top + (rect.bottom - rect.top) * aim.down; }

    std::deque<Step> m_steps;
    std::vector<Step> m_added;
    bool m_inStep = false;
    bool m_pressed = false;                         // a mouse button
    std::optional<CommandPointer> m_hiddenPointer;  // as it was before a picture
    Clock::time_point m_stepBegin{};
    std::vector<std::string> m_before;

    static inline UiTask* s_inputOwner = nullptr;
    static inline Clock::time_point s_lastRelease{};
};

using UiScript = std::function<void(UiTask&, const Engine::Commands::CommandArguments&)>;

// Registers a command whose steps `script` adds. It needs a window that is drawn.
inline void RegisterUiCommand(Engine::Commands::Command command, UiScript script)
{
    command.needsWindow = true;
    RegisterEditorCommand(std::move(command), [script = std::move(script)](EditorCommandContext& context,
        const Engine::Commands::CommandArguments& arguments) -> Engine::Commands::CommandOutcome
    {
        if (!context.ui) return Engine::Commands::CommandResult::Failure("This editor's UI package cannot be driven by commands.");
        if (IsIconic(static_cast<HWND>(context.window.GetHWND())))
            return Engine::Commands::CommandResult::Failure("The editor window is minimized, so its UI is not drawn. Restore it first.");
        auto task = std::make_shared<UiTask>(context);
        try { script(*task, arguments); }
        catch (const UiFailure& failure) { return Engine::Commands::CommandResult::Failure(failure.message, failure.exitCode); }
        return Engine::Commands::CommandOutcome::Poll([task] { return task->Update(); });
    });
}
}
