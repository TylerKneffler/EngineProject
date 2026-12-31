#pragma once
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string_view>

namespace Engine::Core
{
// Puts as much of the text as fits into an edit box's buffer.
template <std::size_t Size>
void CopyText(char (&buffer)[Size], std::string_view text)
{
    const std::size_t length = std::min(text.size(), Size - 1);
    std::memcpy(buffer, text.data(), length);
    buffer[length] = '\0';
}
}
