#pragma once

#include <chrono>
#include <vector>

// Standard library only.
namespace Engine::Editor
{
// Where a command uses the mouse, for the person watching: a red dot over the
// editor's windows with a ring at each press and a trail while dragging. The
// user's own cursor is not touched, and captures do not show it. Positions are
// desktop pixels, as ImGui has them. Main thread.
class CommandPointer
{
public:
    using Clock = std::chrono::steady_clock;
    struct Point { float x = 0.f, y = 0.f; };

    // Every frame, or whenever it changes. The dot stays a moment after the last call.
    void Update(Point position, bool down, Clock::time_point now = Clock::now());
    // A press and release at once.
    void Click(Point position, Clock::time_point now = Clock::now());

    // 1 while in use, then down to 0.
    float Opacity(Clock::time_point now = Clock::now()) const;
    bool IsVisible(Clock::time_point now = Clock::now()) const { return Opacity(now) > 0.f; }
    Point Position() const { return m_position; }
    bool IsDown() const { return m_down; }
    // From 0 at a press to 1 when its ring is gone.
    float Ring(Clock::time_point now = Clock::now()) const;
    Point Pressed() const { return m_pressed; }
    // The way of the last drag; fewer than two points without one.
    const std::vector<Point>& Trail() const { return m_trail; }

private:
    Point m_position, m_pressed;
    bool m_down = false;
    bool m_used = false, m_everPressed = false;
    Clock::time_point m_lastUse{}, m_pressTime{};
    std::vector<Point> m_trail;
};
}
