#include "Core/Components/Materials/ToonLook.h"
#include "Core/Components/Materials/Texture.h"

namespace Engine::Components
{
using Engine::Serialization::JsonValue;
namespace
{
JsonValue List(const glm::vec4& value)
{
    return JsonValue::MakeArray().Push(JsonValue(value.x)).Push(JsonValue(value.y)).Push(JsonValue(value.z)).Push(JsonValue(value.w));
}
void Take(const JsonValue& data, const char* name, glm::vec4& value)
{
    const auto& list = data[name];
    if (list.ArraySize() == 4) for (int i = 0; i < 4; ++i) value[i] = list.ArrayAt(static_cast<size_t>(i)).AsFloat();
}
}

const char* const ToonLook::Entries[10] = { "toonLook", "edgeEnabled", "edgeWidth", "edgeColor", "sphereMode", "sphereTint", "sphereTexture",
    "builtinToon", "toonTint", "toonTexture" };

bool ToonLook::Neutral() const
{
    return !edgeEnabled && edgeWidth == 0.f && edgeColor == glm::vec4(0.f) && sphereMode == 0 && sphereTint == glm::vec4(1.f) && !sphereTexture &&
        builtinToon < 0 && toonTint == glm::vec4(1.f) && !toonTexture;
}

void ToonLook::Read(const JsonValue& data, const Load& load)
{
    const bool marked = data.Has("toonLook");
    if (marked && !data["toonLook"].AsBool()) { *this = {}; return; }
    if (data.Has("edgeEnabled")) edgeEnabled = data["edgeEnabled"].AsBool();
    if (data.Has("edgeWidth")) edgeWidth = data["edgeWidth"].AsFloat();
    Take(data, "edgeColor", edgeColor);
    if (data.Has("sphereMode")) sphereMode = data["sphereMode"].AsInt();
    Take(data, "sphereTint", sphereTint);
    if (data.Has("sphereTexture")) sphereTexture = load(data["sphereTexture"].AsString());
    if (data.Has("builtinToon")) builtinToon = data["builtinToon"].AsInt();
    Take(data, "toonTint", toonTint);
    if (data.Has("toonTexture")) toonTexture = load(data["toonTexture"].AsString());
    used = marked || used || !Neutral();
}

void ToonLook::Write(JsonValue& data, bool everything) const
{
    data.Set("toonLook", JsonValue(used));
    if (!used && !everything) return;
    const auto path = [](const std::shared_ptr<Texture>& texture) { return JsonValue(texture ? texture->GetFilePath() : std::string()); };
    data.Set("edgeEnabled", JsonValue(edgeEnabled)).Set("edgeWidth", JsonValue(edgeWidth)).Set("edgeColor", List(edgeColor))
        .Set("sphereMode", JsonValue(sphereMode)).Set("sphereTint", List(sphereTint)).Set("sphereTexture", path(sphereTexture))
        .Set("builtinToon", JsonValue(builtinToon)).Set("toonTint", List(toonTint)).Set("toonTexture", path(toonTexture));
}
}
