#include "Core/Components/Animation/FaceCapture.h"
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/ControlRigBuilder.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace Engine::Components::FaceCapture
{
const std::array<const char*, ShapeCount> ShapeNames
{
    "eyeBlinkLeft", "eyeLookDownLeft", "eyeLookInLeft", "eyeLookOutLeft", "eyeLookUpLeft", "eyeSquintLeft", "eyeWideLeft",
    "eyeBlinkRight", "eyeLookDownRight", "eyeLookInRight", "eyeLookOutRight", "eyeLookUpRight", "eyeSquintRight", "eyeWideRight",
    "jawForward", "jawLeft", "jawRight", "jawOpen", "mouthClose", "mouthFunnel", "mouthPucker", "mouthLeft", "mouthRight",
    "mouthSmileLeft", "mouthSmileRight", "mouthFrownLeft", "mouthFrownRight", "mouthDimpleLeft", "mouthDimpleRight",
    "mouthStretchLeft", "mouthStretchRight", "mouthRollLower", "mouthRollUpper", "mouthShrugLower", "mouthShrugUpper",
    "mouthPressLeft", "mouthPressRight", "mouthLowerDownLeft", "mouthLowerDownRight", "mouthUpperUpLeft", "mouthUpperUpRight",
    "browDownLeft", "browDownRight", "browInnerUp", "browOuterUpLeft", "browOuterUpRight", "cheekPuff", "cheekSquintLeft",
    "cheekSquintRight", "noseSneerLeft", "noseSneerRight", "tongueOut"
};

namespace
{
// "eyeBlink_L", "EyeBlinkLeft" and "eyeBlinkLeft" are one shape.
int ShapeOf(std::string_view name)
{
    const auto plain = [](std::string_view text)
    {
        std::string result;
        for (const char c : text) if (c != '_' && c != ' ') result += static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        return result;
    };
    std::string wanted = plain(name);
    if (name.size() > 2 && name[name.size() - 2] == '_')
    {
        const char side = name.back();
        if (side == 'L' || side == 'l') wanted.replace(wanted.size() - 1, 1, "left");
        if (side == 'R' || side == 'r') wanted.replace(wanted.size() - 1, 1, "right");
    }
    static const std::array<std::string, ShapeCount> names = [&]
    { std::array<std::string, ShapeCount> made; for (size_t i = 0; i < ShapeCount; ++i) made[i] = plain(ShapeNames[i]); return made; }();
    const auto found = std::find(names.begin(), names.end(), wanted);
    return found == names.end() ? -1 : static_cast<int>(found - names.begin());
}
int Shape(const char* name) { return ShapeOf(name); }

uint32_t Big32(std::string_view data, size_t at)
{
    const auto byte = [&](size_t i) { return static_cast<uint32_t>(static_cast<unsigned char>(data[at + i])); };
    return byte(0) << 24 | byte(1) << 16 | byte(2) << 8 | byte(3);
}
float BigFloat(std::string_view data, size_t at)
{
    const uint32_t bits = Big32(data, at);
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return std::isfinite(value) ? value : 0.f;
}
bool Number(std::string_view text, float& value)
{
    const std::string copy(text);
    char* end = nullptr;
    value = std::strtof(copy.c_str(), &end);
    while (end && (*end == ' ' || *end == '\r')) ++end;
    return end && end != copy.c_str() && !*end && std::isfinite(value);
}

// Version (1 or 4 bytes), device id and name as strings with a length, frame
// time, frame rate, a count of 61 and as many big-endian floats.
bool ReadLiveLink(std::string_view data, Frame& frame)
{
    // The values end the packet: looked for from there, every version reads alike.
    constexpr size_t Values = 61, Size = Values * 4 + 1;
    if (data.size() < Size + 20 || static_cast<unsigned char>(data[data.size() - Size]) != Values || static_cast<unsigned char>(data[0]) > 16) return false;
    const size_t start = data.size() - Size + 1;
    for (size_t i = 0; i < ShapeCount; ++i) frame.shapes[i] = std::clamp(BigFloat(data, start + i * 4), 0.f, 1.f);
    for (size_t i = 0; i < 3; ++i) frame.head[i] = std::clamp(BigFloat(data, start + (ShapeCount + i) * 4), -2.f, 2.f) * 57.29578f; // radians
    frame.hasHead = true;
    return true;
}

// "mouthSmile_R-12|eyeBlink_L&7|...|=head#x,y,z,...|rightEye#...|".
bool ReadFacialMocap(std::string_view data, Frame& frame)
{
    const size_t head = data.find("=head#");
    if (data.find('|') == std::string_view::npos || (data[0] < 'a' || data[0] > 'z')) return false;
    size_t found = 0;
    const std::string_view shapes = data.substr(0, head == std::string_view::npos ? data.size() : head);
    for (size_t start = 0; start < shapes.size();)
    {
        const size_t end = std::min(shapes.find('|', start), shapes.size());
        const std::string_view item = shapes.substr(start, end - start);
        // '&' in the second version, whose numbers may be below 0.
        size_t split = item.find('&');
        if (split == std::string_view::npos) split = item.find('-');
        float value = 0.f;
        if (split != std::string_view::npos)
            if (const int shape = ShapeOf(item.substr(0, split)); shape >= 0 && Number(item.substr(split + 1), value))
            { frame.shapes[static_cast<size_t>(shape)] = std::clamp(value / 100.f, 0.f, 1.f); ++found; }
        start = end + 1;
    }
    if (head != std::string_view::npos)
    {
        float angles[3] {};
        size_t start = head + 6, read = 0;
        for (; read < 3 && start < data.size(); ++read)
        {
            const size_t end = std::min(data.find_first_of(",|", start), data.size());
            if (!Number(data.substr(start, end - start), angles[read])) break;
            start = end + 1;
        }
        // Euler X nods, Y turns.
        if (read == 3) { frame.head[0] = angles[1]; frame.head[1] = angles[0]; frame.head[2] = angles[2]; frame.hasHead = true; }
    }
    return found > 0;
}

// One OSC message or a bundle of them.
Packet ReadOsc(std::string_view data, Frame& frame, int depth = 0)
{
    const auto padded = [](size_t size) { return (size + 4) / 4 * 4; };
    if (data.size() >= 16 && data.substr(0, 8) == std::string_view("#bundle\0", 8) && depth < 4)
    {
        Packet result = Packet::None;
        for (size_t at = 16; at + 4 <= data.size();)
        {
            const size_t size = Big32(data, at);
            if (size > data.size() - at - 4) break;
            result = std::max(result, ReadOsc(data.substr(at + 4, size), frame, depth + 1));
            at += 4 + size;
        }
        return result;
    }
    const size_t addressEnd = data.find('\0');
    if (addressEnd == std::string_view::npos) return Packet::None;
    const std::string_view address = data.substr(0, addressEnd);
    if (address == "/VMC/Ext/Blend/Apply") return Packet::Complete;
    if (address != "/VMC/Ext/Blend/Val") return address.substr(0, 5) == "/VMC/" ? Packet::Part : Packet::None;
    size_t at = padded(addressEnd);
    if (at + 4 > data.size() || data.substr(at, 3) != ",sf") return Packet::None;
    at += 4;
    const size_t nameEnd = data.find('\0', at);
    if (nameEnd == std::string_view::npos) return Packet::None;
    const std::string_view name = data.substr(at, nameEnd - at);
    at += padded(nameEnd - at);
    if (at + 4 > data.size()) return Packet::None;
    if (const int shape = ShapeOf(name); shape >= 0) frame.shapes[static_cast<size_t>(shape)] = std::clamp(BigFloat(data, at), 0.f, 1.f);
    return Packet::Part;
}
}

Packet ReadPacket(std::string_view data, Frame& frame)
{
    if (data.empty()) return Packet::None;
    if (data[0] == '#' || data[0] == '/') return ReadOsc(data, frame);
    return ReadLiveLink(data, frame) || ReadFacialMocap(data, frame) ? Packet::Complete : Packet::None;
}

bool ReadCsv(std::string_view text, std::vector<Frame>& frames, std::string& error)
{
    frames.clear();
    if (text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);
    const auto line = [&](std::vector<std::string_view>& cells)
    {
        cells.clear();
        if (text.empty()) return false;
        const size_t end = std::min(text.find('\n'), text.size());
        std::string_view row = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        if (!row.empty() && row.back() == '\r') row.remove_suffix(1);
        for (size_t start = 0; start <= row.size();)
        {
            const size_t comma = std::min(row.find(',', start), row.size());
            cells.push_back(row.substr(start, comma - start));
            start = comma + 1;
        }
        return true;
    };
    std::vector<std::string_view> cells;
    if (!line(cells)) { error = "The file is empty."; return false; }
    int timeColumn = -1, headColumns[3] { -1, -1, -1 };
    std::vector<int> shapes(cells.size(), -1);
    size_t known = 0;
    for (size_t i = 0; i < cells.size(); ++i)
    {
        if (cells[i] == "Timecode") timeColumn = static_cast<int>(i);
        for (int axis = 0; axis < 3; ++axis) if (cells[i] == std::array<const char*, 3>{ "HeadYaw", "HeadPitch", "HeadRoll" }[static_cast<size_t>(axis)]) headColumns[axis] = static_cast<int>(i);
        shapes[i] = ShapeOf(cells[i]);
        known += shapes[i] >= 0;
    }
    if (timeColumn < 0 || known < 10) { error = "This is no Live Link Face recording: its first line has no 'Timecode' and names of face shapes."; return false; }
    // "17:34:09:21.348" counts frames of a second after the last colon.
    struct Code { double seconds; double frame; };
    std::vector<Code> codes;
    double highest = 0.;
    while (line(cells))
    {
        if (cells.size() < shapes.size()) continue;
        double parts[4] {};
        int count = 0;
        const std::string code(cells[static_cast<size_t>(timeColumn)]);
        for (const char* at = code.c_str(); count < 4; ++at)
        {
            char* end = nullptr;
            parts[count] = std::strtod(at, &end);
            if (end == at) break;
            ++count;
            at = end;
            if (*at != ':' && *at != ';') break;
        }
        if (count != 4) continue;
        Frame frame;
        for (size_t i = 0; i < shapes.size(); ++i)
            if (float value = 0.f; shapes[i] >= 0 && Number(cells[i], value)) frame.shapes[static_cast<size_t>(shapes[i])] = std::clamp(value, 0.f, 1.f);
        frame.hasHead = headColumns[0] >= 0 && headColumns[1] >= 0 && headColumns[2] >= 0;
        for (int axis = 0; axis < 3 && frame.hasHead; ++axis)
            if (float value = 0.f; Number(cells[static_cast<size_t>(headColumns[axis])], value)) frame.head[axis] = value * 57.29578f;
        codes.push_back({ parts[0] * 3600. + parts[1] * 60. + parts[2], parts[3] });
        highest = std::max(highest, parts[3]);
        frames.push_back(frame);
    }
    if (frames.empty()) { error = "The recording has no frames."; return false; }
    // The rate is not written down; the frame numbers of a full second tell it.
    double rate = 60.;
    for (const double usual : { 24., 25., 30., 60. }) if (highest < usual) { rate = usual; break; }
    if (highest >= 60.) rate = std::floor(highest) + 1.;
    const double first = codes.front().seconds + codes.front().frame / rate;
    double last = 0.;
    for (size_t i = 0; i < frames.size(); ++i)
    {
        double time = codes[i].seconds + codes[i].frame / rate - first;
        if (time < 0.) time += 86400.; // past midnight
        last = frames[i].time = std::max(time, last);
    }
    return true;
}

std::vector<Link> Map(const ControlRig& rig)
{
    std::vector<Link> links;
    const auto link = [&](const std::string& name, std::initializer_list<std::pair<const char*, float>> up, std::initializer_list<std::pair<const char*, float>> down = {})
    {
        const auto* parameter = rig.FindParameter(name);
        if (!parameter) return false;
        Link made;
        made.parameter = name;
        if (parameter->maximum > 0.f) for (const auto& [shape, amount] : up) made.shapes.emplace_back(static_cast<size_t>(Shape(shape)), amount * parameter->maximum);
        if (parameter->minimum < 0.f) for (const auto& [shape, amount] : down) made.shapes.emplace_back(static_cast<size_t>(Shape(shape)), amount * parameter->minimum);
        if (!made.shapes.empty()) links.push_back(std::move(made));
        return true;
    };
    // The face board, for one side or both.
    link("Brow L", { { "browOuterUpLeft", 1.f } }, { { "browDownLeft", 1.f } });
    link("Brow R", { { "browOuterUpRight", 1.f } }, { { "browDownRight", 1.f } });
    link("Brow", { { "browOuterUpLeft", .5f }, { "browOuterUpRight", .5f } }, { { "browDownLeft", .5f }, { "browDownRight", .5f } });
    link("Brow Tilt L", { { "browInnerUp", 1.f } }, { { "browDownLeft", .6f } });
    link("Brow Tilt R", { { "browInnerUp", 1.f } }, { { "browDownRight", .6f } });
    link("Brow Tilt", { { "browInnerUp", 1.f } }, { { "browDownLeft", .3f }, { "browDownRight", .3f } });
    link("Blink L", { { "eyeBlinkLeft", 1.f } }, { { "eyeWideLeft", 1.f } });
    link("Blink R", { { "eyeBlinkRight", 1.f } }, { { "eyeWideRight", 1.f } });
    link("Blink", { { "eyeBlinkLeft", .5f }, { "eyeBlinkRight", .5f } }, { { "eyeWideLeft", .5f }, { "eyeWideRight", .5f } });
    link("Squint L", { { "eyeSquintLeft", 1.f } });
    link("Squint R", { { "eyeSquintRight", 1.f } });
    link("Squint", { { "eyeSquintLeft", .5f }, { "eyeSquintRight", .5f } });
    link("Smile L", { { "mouthSmileLeft", 1.f } }, { { "mouthFrownLeft", 1.f } });
    link("Smile R", { { "mouthSmileRight", 1.f } }, { { "mouthFrownRight", 1.f } });
    link("Smile", { { "mouthSmileLeft", .5f }, { "mouthSmileRight", .5f } }, { { "mouthFrownLeft", .5f }, { "mouthFrownRight", .5f } });
    link("Mouth Width L", { { "mouthStretchLeft", 1.f } }, { { "mouthPucker", 1.f } });
    link("Mouth Width R", { { "mouthStretchRight", 1.f } }, { { "mouthPucker", 1.f } });
    link("Mouth Width", { { "mouthStretchLeft", .5f }, { "mouthStretchRight", .5f } }, { { "mouthPucker", 1.f } });
    for (const char* name : { "Cheeks", "Cheeks L", "Cheeks R" }) link(name, { { "cheekPuff", 1.f } });
    for (const char* name : { "Tongue", "Tongue L", "Tongue R" }) link(name, { { "tongueOut", 1.f } });
    // + is the character's left: the left eye turns out, the right one in.
    link("Look X", { { "eyeLookOutLeft", .5f }, { "eyeLookInRight", .5f } }, { { "eyeLookInLeft", .5f }, { "eyeLookOutRight", .5f } });
    link("Look Y", { { "eyeLookUpLeft", .5f }, { "eyeLookUpRight", .5f } }, { { "eyeLookDownLeft", .5f }, { "eyeLookDownRight", .5f } });
    link("Mouth X", { { "mouthLeft", 1.f }, { "jawLeft", .5f } }, { { "mouthRight", 1.f }, { "jawRight", .5f } });
    const bool jaw = link("Jaw", { { "jawOpen", 1.f } });
    // Only vowels: an open mouth is an A unless the lips are round.
    if (!jaw)
    {
        const bool rounds = link("Mouth O", { { "mouthFunnel", 1.f } });
        const bool puckers = link("Mouth U", { { "mouthPucker", .9f } });
        link("Mouth A", { { "jawOpen", 1.2f }, { "mouthFunnel", rounds ? -.6f : 0.f }, { "mouthPucker", puckers ? -.4f : 0.f } });
        link("Mouth I", { { "mouthStretchLeft", .4f }, { "mouthStretchRight", .4f } });
    }
    // A slider of a single ARKit shape, which none above has taken.
    for (const auto& parameter : rig.parameters)
    {
        const int shape = ShapeOf(parameter.name.substr(std::min(parameter.name.size(), parameter.name.rfind('.') + 1)));
        if (shape < 0 || std::any_of(links.begin(), links.end(), [&](const auto& item) { return item.parameter == parameter.name; })) continue;
        links.push_back({ parameter.name, { { static_cast<size_t>(shape), parameter.maximum } } });
    }
    return links;
}

void Smooth(const Frame& previous, Frame& frame, float seconds)
{
    const double passed = frame.time - previous.time;
    if (seconds <= 0.f || passed < 0.) return;
    const float rest = static_cast<float>(std::exp(-passed / seconds));
    for (size_t i = 0; i < ShapeCount; ++i) frame.shapes[i] += (previous.shapes[i] - frame.shapes[i]) * rest;
    if (previous.hasHead && frame.hasHead) for (int i = 0; i < 3; ++i) frame.head[i] += (previous.head[i] - frame.head[i]) * rest;
}

std::vector<std::pair<std::string, float>> Values(const ControlRig& rig, const std::vector<Link>& links, const Frame& frame, const Settings& settings)
{
    std::vector<std::pair<std::string, float>> values;
    for (const auto& link : links)
    {
        const auto* parameter = rig.FindParameter(link.parameter);
        if (!parameter) continue;
        float value = 0.f;
        for (const auto& [shape, amount] : link.shapes)
        {
            const float rest = std::clamp(settings.neutral[shape], 0.f, .95f);
            value += std::max(0.f, frame.shapes[shape] - rest) / (1.f - rest) * amount;
        }
        value *= settings.strength;
        values.emplace_back(link.parameter, std::clamp(value, std::min(parameter->minimum, parameter->maximum), std::max(parameter->minimum, parameter->maximum)));
    }
    // Head parameters, for a rig that has some, in degrees.
    if (frame.hasHead)
        for (size_t axis = 0; axis < 3; ++axis)
            if (const auto* parameter = rig.FindParameter(std::array<const char*, 3>{ "Head Yaw", "Head Pitch", "Head Roll" }[axis]))
                values.emplace_back(parameter->name, std::clamp(frame.head[axis], std::min(parameter->minimum, parameter->maximum), std::max(parameter->minimum, parameter->maximum)));
    return values;
}
}
