#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Engine::Components { class ControlRig; }
// A captured face: ARKit's 52 shapes, as phone apps send or record them, and
// what they mean for a control rig's parameters.
namespace Engine::Components::FaceCapture
{
inline constexpr size_t ShapeCount = 52;
// ARKit's names in Live Link Face's order: "eyeBlinkLeft", ... "tongueOut".
extern const std::array<const char*, ShapeCount> ShapeNames;

struct Frame
{
    double time = 0.;                   // seconds; of a recording
    std::array<float, ShapeCount> shapes {}; // 0 to 1
    float head[3] {};                   // yaw, pitch and roll in degrees
    bool hasHead = false;
};

enum class Packet { None, Part, Complete };
// Reads any of the packets of Live Link Face (Epic), iFacialMocap and the VMC
// protocol (OSC: VSeeFace, VMagicMirror, Meowface and others) into the frame.
// Part: a VMC packet whose frame goes on in the next one.
Packet ReadPacket(std::string_view data, Frame& frame);
// A Live Link Face recording (.csv).
bool ReadCsv(std::string_view text, std::vector<Frame>& frames, std::string& error);

struct Link
{
    std::string parameter;
    std::vector<std::pair<size_t, float>> shapes; // and how much of each, in the parameter's units
};
// Which shapes move which parameters: those of the face board by what they mean,
// others that are named like a shape directly.
std::vector<Link> Map(const ControlRig& rig);

struct Settings
{
    float strength = 1.f;
    // The face at rest, which reads as 0 afterwards.
    std::array<float, ShapeCount> neutral {};
};
// Follows quick changes over this many seconds: takes the camera's trembling out.
void Smooth(const Frame& previous, Frame& frame, float seconds);
std::vector<std::pair<std::string, float>> Values(const ControlRig& rig, const std::vector<Link>& links, const Frame& frame, const Settings& settings = {});
}
