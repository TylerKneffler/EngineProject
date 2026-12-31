#include "Editor/Commands/EditorCommandText.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace Engine::Editor
{
using Engine::Serialization::JsonValue;

std::string Lower(std::string text)
{
    for (char& character : text) character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    return text;
}

// The shortest text that reads back as the same float: 0.3, not 0.300000012.
std::string NumberText(double number)
{
    char text[40];
    if (number == std::floor(number) && std::abs(number) < 1e15) { std::snprintf(text, sizeof(text), "%.0f", number); return text; }
    for (int precision = 6; precision < 10; ++precision)
    {
        std::snprintf(text, sizeof(text), "%.*g", precision, number);
        if (std::strtof(text, nullptr) == static_cast<float>(number)) return text;
    }
    return text;
}

JsonValue Tidy(const JsonValue& value)
{
    if (value.IsNumber()) return JsonValue(std::strtod(NumberText(value.AsDouble()).c_str(), nullptr));
    if (!value.IsArray()) return value;
    JsonValue result = JsonValue::MakeArray();
    for (size_t index = 0; index < value.ArraySize(); ++index) result.Push(Tidy(value.ArrayAt(index)));
    return result;
}

std::string ValueText(const JsonValue& value)
{
    if (value.IsString()) return value.AsString();
    if (value.IsNumber()) return NumberText(value.AsDouble());
    if (value.IsArray())
    {
        // As it can be typed: 0.1,0.2,0.3
        std::string text;
        for (size_t index = 0; index < value.ArraySize(); ++index)
            text += (index ? "," : "") + ValueText(value.ArrayAt(index));
        return text;
    }
    return Engine::Serialization::JsonWriteCompact(value);
}

std::string Joined(const std::vector<std::string>& values)
{
    std::string text;
    for (const auto& value : values) text += (text.empty() ? "" : ", ") + (value.empty() ? std::string("\"\"") : value);
    return text;
}

std::string Counted(size_t count, const std::string& noun)
{
    return std::to_string(count) + " " + noun + (count == 1 ? "" : "s");
}

std::string Similar(const std::vector<std::string>& values, const std::string& wanted)
{
    std::string text;
    size_t count = 0;
    const std::string plain = Lower(wanted);
    for (const auto& value : values)
    {
        if (plain.empty() || count == 12) break;
        const std::string candidate = Lower(value);
        if (candidate.find(plain) == std::string::npos && plain.find(candidate) == std::string::npos) continue;
        text += "\n  " + value;
        ++count;
    }
    return text.empty() ? text : "\nSimilar:" + text;
}
}
