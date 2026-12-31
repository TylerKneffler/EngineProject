#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// The fonts of texts that name none, and those for characters the chosen font
// lacks. Windows has Segoe UI; every other system gets Selawik from the
// engine's assets (Assets/Fonts), whose letters are as wide.
namespace Engine::UI
{
// The file's bytes; empty when it cannot be read.
std::vector<uint8_t> ReadFontFile(const std::filesystem::path& path);
// Empty when there is none. bold: a heavier one, else empty.
const std::filesystem::path& DefaultFont(bool bold = false);
// Of this system, for scripts such as Japanese, Korean or Greek, and symbols. In the order to ask them.
const std::vector<std::string>& ScriptFonts();
// Below Assets: what a game for another system than Windows needs with it.
const std::vector<std::string>& BundledFonts();
}
