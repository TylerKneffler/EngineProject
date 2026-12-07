#pragma once
#include <glm/glm.hpp>

namespace Engine::Components
{
// A component that turns its object's camera from input (a look controller),
// for the pipelined frame's late latch (todo.md "frame as a pipeline", B4):
// a frame is recorded while the next update runs, so just before recording
// the renderer asks for the view direction the newest input gives and draws
// the frame with it. Mouse look then reaches the image a frame sooner;
// movement and everything else stay as prepared.
//
// Implement it on a Component (multiple inheritance); the renderer finds it
// among the camera object's components.
class CameraLateLatch
{
public:
    virtual ~CameraLateLatch() = default;
    // Owner thread, before the next update runs: the world-space view
    // direction and up vector the next update will give the camera for the
    // current input snapshot (Engine::Core::CurrentNativeInputSnapshot),
    // without changing any state. False when the look does not change (no
    // movement, look inactive): the frame keeps its prepared view.
    virtual bool LateLatchLook(glm::vec3& forward, glm::vec3& up) const = 0;
};
}
