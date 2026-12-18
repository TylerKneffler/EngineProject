#pragma once

#include <string>

// Edits one animation of a .spritesheet file in place, keeping everything else in it as written
// (the frame timeline of the asset inspector and `engine spritesheet frame|clip` use these).
// Each returns false with the reason in error.
namespace Engine::Rendering::SpriteSheetEditing
{
// index -1: every frame of the animation.
bool SetFrameDuration(const std::string& sheet, const std::string& animation, int index, float seconds, std::string& error);
bool MoveFrame(const std::string& sheet, const std::string& animation, int index, int to, std::string& error);
bool DuplicateFrame(const std::string& sheet, const std::string& animation, int index, std::string& error);
bool DeleteFrame(const std::string& sheet, const std::string& animation, int index, std::string& error);
// An empty name removes the frame's event.
bool SetFrameEvent(const std::string& sheet, const std::string& animation, int index, const std::string& event, std::string& error);
bool SetLoop(const std::string& sheet, const std::string& animation, bool loop, std::string& error);
}
