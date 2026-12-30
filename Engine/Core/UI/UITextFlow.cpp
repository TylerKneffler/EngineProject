#include "Core/UI/UITextFlow.h"
#include "Core/UI/Kit/FontAtlas.h"

namespace Engine::UI
{
namespace
{
// Written without spaces, so a line may end after each.
bool IsIdeographic(uint32_t c)
{
    return (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7A3) || (c >= 0xF900 && c <= 0xFAFF) ||
        (c >= 0xFF00 && c <= 0xFFEF) || (c >= 0x20000 && c <= 0x3FFFF);
}

bool StartsNoLine(uint32_t c)
{
    switch (c)
    {
    case 0x3001: case 0x3002: case 0x3005: case 0x3009: case 0x300B: case 0x300D: case 0x300F: case 0x3011: case 0x3015:
    case 0x30FB: case 0x30FC: case 0xFF01: case 0xFF09: case 0xFF0C: case 0xFF0E: case 0xFF1A: case 0xFF1B: case 0xFF1F:
    // Small kana.
    case 0x3041: case 0x3043: case 0x3045: case 0x3047: case 0x3049: case 0x3063: case 0x3083: case 0x3085: case 0x3087:
    case 0x30A1: case 0x30A3: case 0x30A5: case 0x30A7: case 0x30A9: case 0x30C3: case 0x30E3: case 0x30E5: case 0x30E7:
    case '!': case ')': case ',': case '.': case ':': case ';': case '?':
        return true;
    default: return false;
    }
}

bool EndsNoLine(uint32_t c)
{
    return c == 0x3008 || c == 0x300A || c == 0x300C || c == 0x300E || c == 0x3010 || c == 0x3014 || c == 0xFF08 || c == '(';
}
}

std::vector<std::string> WrapText(const std::string& text, bool wrap, float maxWidth,
    const std::function<float(const std::string&)>& measure)
{
    std::vector<std::string> lines;
    std::string line, word;
    bool spaceBefore = false;
    uint32_t previous = 0;      // of the word so far
    const auto flushWord = [&]()
    {
        if (word.empty()) return;
        std::string candidate = line.empty() ? word : line + (spaceBefore ? " " : "") + word;
        if (wrap && !line.empty() && measure(candidate) > maxWidth)
        {
            lines.push_back(std::move(line));
            line = std::move(word);
        }
        else line = std::move(candidate);
        word.clear();
        spaceBefore = false;
        previous = 0;
    };
    for (size_t offset = 0; offset < text.size();)
    {
        const uint32_t character = UiKit::DecodeUtf8(text, offset);
        if (character == '\n')
        {
            flushWord();
            lines.push_back(std::move(line));
            line.clear();
            spaceBefore = false;
        }
        else if (character == ' ' || character == '\t')
        {
            flushWord();
            spaceBefore = true;
        }
        else
        {
            if (previous && (IsIdeographic(character) || IsIdeographic(previous)) && !StartsNoLine(character) &&
                !EndsNoLine(previous)) flushWord();
            UiKit::AppendUtf8(word, character);
            previous = character;
        }
    }
    flushWord();
    if (!line.empty() || lines.empty()) lines.push_back(std::move(line));
    return lines;
}

size_t CountCharacters(const std::string& text)
{
    size_t count = 0;
    for (size_t offset = 0; offset < text.size(); ++count) UiKit::DecodeUtf8(text, offset);
    return count;
}

void RemoveLastCharacter(std::string& text)
{
    while (!text.empty())
    {
        const bool inside = (static_cast<unsigned char>(text.back()) & 0xC0) == 0x80;
        text.pop_back();
        if (!inside) break;
    }
}

void AppendTyped(std::string& text, const std::string& typed, int maximum)
{
    size_t count = maximum > 0 ? CountCharacters(text) : 0;
    for (size_t offset = 0; offset < typed.size();)
    {
        const uint32_t character = UiKit::DecodeUtf8(typed, offset);
        if (character < 32 || (character >= 0x7F && character < 0xA0) || character == 0xFFFD) continue;
        if (maximum > 0 && count >= static_cast<size_t>(maximum)) break;
        UiKit::AppendUtf8(text, character);
        ++count;
    }
}
}
