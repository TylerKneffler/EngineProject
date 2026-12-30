#include "Core/Components/Animation/ControlRigBuilder.h"
#include <algorithm>
#include <cctype>
#include <vector>

namespace Engine::Components::ControlRigBuilder
{
namespace
{
bool EndsWith(const std::string& text, const char* end)
{
    const std::string wanted(end);
    return text.size() >= wanted.size() && text.compare(text.size() - wanted.size(), wanted.size(), wanted) == 0;
}
}

MorphName Split(const std::string& raw)
{
    MorphName result;
    std::string name = raw;
    const auto single = [](const std::string& text) { return text == "L" || text == "R" || text == "l" || text == "r"; };
    if (const size_t colon = name.rfind(':'); colon != std::string::npos) name.erase(0, colon + 1);
    if (const size_t dot = name.rfind('.'); dot != std::string::npos && dot + 1 < name.size() && !single(name.substr(dot + 1)))
        name.erase(0, dot + 1);
    for (const auto& [mark, side] : { std::pair<std::string, Side>{ u8"左", Side::Left }, { u8"右", Side::Right } })
        if (name.size() > mark.size() && name.compare(0, mark.size(), mark) == 0) { name.erase(0, mark.size()); result.side = side; }
        else if (name.size() > mark.size() && EndsWith(name, mark.c_str())) { name.erase(name.size() - mark.size()); result.side = side; }
    std::vector<std::string> words(1);
    const auto lower = [](char c) { return c >= 'a' && c <= 'z'; };
    const auto upper = [](char c) { return c >= 'A' && c <= 'Z'; };
    for (size_t i = 0; i < name.size(); ++i)
    {
        const char c = name[i];
        const bool plain = static_cast<unsigned char>(c) < 0x80;
        if (plain && !std::isalnum(static_cast<unsigned char>(c))) { words.emplace_back(); continue; }
        if (i && upper(c) && (lower(name[i - 1]) || (upper(name[i - 1]) && i + 1 < name.size() && lower(name[i + 1])))) words.emplace_back();
        words.back() += plain ? static_cast<char>(std::tolower(static_cast<unsigned char>(c))) : c;
    }
    words.erase(std::remove(words.begin(), words.end(), std::string()), words.end());
    const auto sideOf = [](const std::string& word)
    { return word == "left" || word == "l" ? Side::Left : word == "right" || word == "r" ? Side::Right : Side::None; };
    if (result.side == Side::None && words.size() > 1)
        for (const bool last : { true, false })
            if (const Side side = sideOf(last ? words.back() : words.front()); side != Side::None)
            {
                result.side = side;
                words.erase(last ? words.end() - 1 : words.begin());
                break;
            }
    // "J_Adj_L_FaceEye": a side between other words.
    if (result.side == Side::None)
        for (size_t i = 1; i + 1 < words.size(); ++i)
            if (const Side side = sideOf(words[i]); side != Side::None) { result.side = side; words.erase(words.begin() + i); break; }
    for (const auto& word : words) result.base += word;
    return result;
}
}
