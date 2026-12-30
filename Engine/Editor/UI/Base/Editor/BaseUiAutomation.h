#pragma once

#include "Core/UI/Kit/Context.h"
#include "Editor/UI/IUiAutomation.h"
#include <chrono>
#include <functional>

namespace Engine::Editor
{
// The toolkit records what it draws itself; this translates it, and keeps the user's input out while a command has it.
class BaseUiAutomation final : public IUiAutomation
{
public:
    BaseUiAutomation(UiKit::Context& ui, void* nativeWindow) : m_ui(ui), m_nativeWindow(nativeWindow) {}

    // ---- For the backend ----
    bool NeedsFrame() const { return m_inputTaken || m_returning || !m_input.empty(); }
    void BeforeFrame();
    void FrameEnded();
    // Where the windows beside the main one are, once they exist: by surface, null for none.
    void FindWindows(const std::function<void*(UiKit::Id surface)>& find);
    // The user's input; false: the UI does not get it now.
    bool UserPasses() const { return !m_inputTaken && !m_returning; }
    bool UserActs() { m_userActive = Clock::now(); return UserPasses(); }
    bool UserMoves(UiKit::Vec2 position) { m_userMouse = position; m_userInside = true; return UserPasses(); }
    bool UserLeaves() { m_userInside = false; return UserPasses(); }

    // ---- IUiAutomation ----
    void Record() override { m_ui.StartRecording(); }
    const UiSnapshot& Snapshot() const override { return m_snapshot; }
    uint32_t HashLabel(const std::string& label, uint32_t parent) const override { return UiKit::Context::Hash(label, parent); }

    bool TakeInput() override;
    void ReturnInput() override;
    void Send(UiInput input) override;
    bool IsKey(const std::string& name) const override { return FindKey(name) != GuiKey_None; }

    void FocusWindow(const std::string& name) override { m_ui.SetWindowFocus(name.c_str()); }
    void ClosePopups() override { m_ui.ClosePopups(); }
    void ScrollTo(const UiItem& item) override;
    bool ScrollBy(uint32_t owner, float lines) override { return m_ui.ScrollBy(owner, lines); }
    void StartTyping(const UiItem& item) override { m_ui.StartTyping(item.id); }
    uint32_t TypingInto() const override { return m_ui.TypingInto(); }
    bool IsTypingNumber() const override { return m_ui.IsTypingNumber(); }
    void StopTyping() override { m_ui.StopTyping(); }
    std::string WindowUnderPointer() const override { return m_ui.WindowUnderMouse(); }

    bool Dock(const std::string& window, const std::string& target, UiDockSide side, float ratio, std::string& error) override;
    void Undock(const std::string& window) override { m_ui.Undock(window); }
    void PlaceWindow(const std::string& window, float x, float y, float width, float height) override;
    void ResetLayout() override;
    bool SaveLayout(const std::string& file, std::string& error) override;
    bool LoadLayout(const std::string& file, std::string& error) override;

private:
    using Clock = std::chrono::steady_clock;
    GuiKey FindKey(const std::string& name) const;
    void Push(const UiInput& input);
    void BuildSnapshot();

    UiKit::Context& m_ui;
    void* m_nativeWindow;
    UiSnapshot m_snapshot;
    bool m_inputTaken = false, m_returning = false;
    std::vector<UiInput> m_input;
    UiKit::Vec2 m_userMouse;
    bool m_userInside = false;
    Clock::time_point m_userActive{};
};
}
