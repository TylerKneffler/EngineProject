#pragma once

#include "Editor/UI/IUiAutomation.h"
#include "Editor/UI/ImGui/Automation/ImGuiTestHooks.h"

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace Engine::Editor
{
// Records what ImGui draws through its test hooks and text log, and replaces
// the input events of the Win32 backend while a command has the input. Created
// and destroyed by ImGuiUiBackend, inside the life of the ImGui context.
class ImGuiUiAutomation final : public IUiAutomation, private ImGuiTestHooks::Listener
{
public:
    ImGuiUiAutomation();
    ~ImGuiUiAutomation() override;
    ImGuiUiAutomation(const ImGuiUiAutomation&) = delete;
    ImGuiUiAutomation& operator=(const ImGuiUiAutomation&) = delete;

    // A frame has to be drawn for something asked here.
    bool NeedsFrame() const { return m_record || m_recording || m_inputTaken || m_returning || !m_actions.empty(); }

    void Record() override { m_record = true; }
    const UiSnapshot& Snapshot() const override { return m_snapshot; }
    uint32_t HashLabel(const std::string& label, uint32_t parent) const override;

    bool TakeInput() override;
    void ReturnInput() override;
    void Send(UiInput input) override;
    bool IsKey(const std::string& name) const override;

    void FocusWindow(const std::string& name) override;
    void ClosePopups() override;
    void ScrollTo(const UiItem& item) override;
    bool ScrollBy(uint32_t owner, float lines) override;
    void StartTyping(const UiItem& item) override;
    uint32_t TypingInto() const override;
    bool IsTypingNumber() const override;
    void StopTyping() override;
    std::string WindowUnderPointer() const override;

    bool Dock(const std::string& window, const std::string& target, UiDockSide side, float ratio,
        std::string& error) override;
    void Undock(const std::string& window) override;
    void PlaceWindow(const std::string& window, float x, float y, float width, float height) override;
    void ResetLayout() override;
    bool SaveLayout(const std::string& file, std::string& error) override;
    bool LoadLayout(const std::string& file, std::string& error) override;

private:
    using Clock = std::chrono::steady_clock;

    void ItemAdded(ImGuiID id, const ImRect& rect, const ImGuiLastItemData* data) override;
    void ItemDescribed(ImGuiID id, const char* label, ImGuiItemStatusFlags flags) override;
    void ItemTooltip(ImGuiID id, const char* text) override;
    void RegionNamed(const char* label, const ImRect& rect) override;

    void BeforeFrame();         // before ImGui reads its input events
    void FrameStarted();        // its widgets can be called
    void FrameEnding();
    void FilterInput();
    void Push(const UiInput& input);

    struct Recorded { UiItem item; std::string text; bool described = false; ImGuiWindow* window = nullptr; };
    Recorded* FindRecorded(ImGuiID id);
    std::string TakeText();     // what was drawn since the last call
    void Attribute(std::string text);
    void AddText(const std::string& text);
    void BuildSnapshot();

    ImGuiContext& m_context;
    std::vector<ImGuiID> m_hooks;

    bool m_record = false, m_recording = false;
    std::vector<Recorded> m_items;
    int m_textItem = -1;                    // the item the next drawn text belongs to
    ImGuiWindow* m_textWindow = nullptr;    // the window of text that belongs to no item
    int m_textStart = 0;
    UiSnapshot m_snapshot;

    bool m_inputTaken = false, m_returning = false;
    std::vector<UiInput> m_input;
    // What the user does, kept up to date to put it back and to not interrupt.
    float m_userX = -FLT_MAX, m_userY = -FLT_MAX;
    ImGuiID m_userViewport = 0;
    std::optional<bool> m_userFocus;        // a focus change while the input was taken
    Clock::time_point m_userActive{};

    std::vector<std::function<void()>> m_actions;   // for the next frame, after NewFrame
    std::string m_layoutToLoad;                     // read before NewFrame
};
}
