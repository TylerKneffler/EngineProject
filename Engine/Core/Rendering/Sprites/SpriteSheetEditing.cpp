#include "Core/Rendering/Sprites/SpriteSheetEditing.h"
#include "Core/Serialization/Json.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <vector>

namespace Engine::Rendering::SpriteSheetEditing
{
namespace
{
using Engine::Serialization::JsonValue;

// Runs edit on the animation's frames (as a list) and its object, then writes the file.
bool Edit(const std::string& sheet, const std::string& animation, std::string& error,
    const std::function<bool(std::vector<JsonValue>& frames, JsonValue& clip)>& edit)
{
    JsonValue root;
    try { root = Engine::Serialization::JsonParseFile(sheet); }
    catch (const std::exception& failure) { error = sheet + " is not a JSON sprite sheet: " + failure.what(); return false; }
    if (!root.IsObject() || !root.Has("animations")) { error = sheet + " has no animations."; return false; }
    JsonValue* clip = nullptr;
    JsonValue& animations = root["animations"];
    if (animations.IsObject() && animations.Has(animation)) clip = &animations[animation];
    else if (animations.IsArray())
        for (size_t index = 0; index < animations.ArraySize(); ++index)
            if (animations.ArrayAt(index).Has("name") && animations.ArrayAt(index)["name"].AsString() == animation)
                clip = &animations.ArrayAt(index);
    if (!clip) { error = sheet + " has no animation '" + animation + "'."; return false; }
    std::vector<JsonValue> frames;
    if (clip->Has("frames"))
        for (size_t index = 0; index < (*clip)["frames"].ArraySize(); ++index)
            frames.push_back((*clip)["frames"].ArrayAt(index));
    if (!edit(frames, *clip)) return false;
    JsonValue list = JsonValue::MakeArray();
    for (JsonValue& frame : frames) list.Push(std::move(frame));
    clip->Set("frames", std::move(list));
    std::ofstream output(std::filesystem::u8path(sheet), std::ios::binary | std::ios::trunc);
    if (!output) { error = "Could not write " + sheet; return false; }
    output << Engine::Serialization::JsonWrite(root) << '\n';
    return static_cast<bool>(output);
}

bool CheckIndex(const std::vector<JsonValue>& frames, int index, std::string& error)
{
    if (index >= 0 && index < static_cast<int>(frames.size())) return true;
    error = "There is no frame " + std::to_string(index) + "; the animation has " + std::to_string(frames.size()) +
        " (counted from 0).";
    return false;
}
}

bool SetFrameDuration(const std::string& sheet, const std::string& animation, int index, float seconds, std::string& error)
{
    return Edit(sheet, animation, error, [&](std::vector<JsonValue>& frames, JsonValue&)
    {
        if (index >= 0 && !CheckIndex(frames, index, error)) return false;
        for (int at = 0; at < static_cast<int>(frames.size()); ++at)
            if (index < 0 || at == index) frames[size_t(at)].Set("duration", JsonValue(std::max(seconds, 0.001f)));
        return true;
    });
}

bool MoveFrame(const std::string& sheet, const std::string& animation, int index, int to, std::string& error)
{
    return Edit(sheet, animation, error, [&](std::vector<JsonValue>& frames, JsonValue&)
    {
        if (!CheckIndex(frames, index, error)) return false;
        to = std::clamp(to, 0, static_cast<int>(frames.size()) - 1);
        JsonValue moved = frames[size_t(index)];
        frames.erase(frames.begin() + index);
        frames.insert(frames.begin() + to, std::move(moved));
        return true;
    });
}

bool DuplicateFrame(const std::string& sheet, const std::string& animation, int index, std::string& error)
{
    return Edit(sheet, animation, error, [&](std::vector<JsonValue>& frames, JsonValue&)
    {
        if (!CheckIndex(frames, index, error)) return false;
        frames.insert(frames.begin() + index + 1, frames[size_t(index)]);
        return true;
    });
}

bool DeleteFrame(const std::string& sheet, const std::string& animation, int index, std::string& error)
{
    return Edit(sheet, animation, error, [&](std::vector<JsonValue>& frames, JsonValue&)
    {
        if (!CheckIndex(frames, index, error)) return false;
        if (frames.size() == 1) { error = "An animation keeps at least one frame."; return false; }
        frames.erase(frames.begin() + index);
        return true;
    });
}

bool SetFrameEvent(const std::string& sheet, const std::string& animation, int index, const std::string& event, std::string& error)
{
    return Edit(sheet, animation, error, [&](std::vector<JsonValue>& frames, JsonValue&)
    {
        if (!CheckIndex(frames, index, error)) return false;
        JsonValue& frame = frames[size_t(index)];
        if (event.empty()) frame.Erase("event");
        else frame.Set("event", JsonValue(event));
        return true;
    });
}

bool SetLoop(const std::string& sheet, const std::string& animation, bool loop, std::string& error)
{
    return Edit(sheet, animation, error, [&](std::vector<JsonValue>&, JsonValue& clip)
    {
        clip.Set("loop", JsonValue(loop));
        return true;
    });
}
}
