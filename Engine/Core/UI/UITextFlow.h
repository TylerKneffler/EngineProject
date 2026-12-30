#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Line breaking and editing of the game UI's text, which is UTF-8. No fonts here: the caller measures.
namespace Engine::UI
{
// Lines no wider than maxWidth (wrap false: only at '\n'). Breaks at spaces, which collapse to one, and between Chinese,
// Japanese and Korean characters, but not before closing punctuation or after an opening bracket.
std::vector<std::string> WrapText(const std::string& text, bool wrap, float maxWidth,
    const std::function<float(const std::string&)>& measure);
size_t CountCharacters(const std::string& text);
// Takes the last whole character off.
void RemoveLastCharacter(std::string& text);
// Appends the printable characters of `typed`, up to `maximum` characters in all (0: no limit).
void AppendTyped(std::string& text, const std::string& typed, int maximum);
}
