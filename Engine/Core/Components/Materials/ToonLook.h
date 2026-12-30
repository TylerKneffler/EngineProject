#pragma once
#include "Core/Serialization/Json.h"
#include <functional>
#include <glm/glm.hpp>
#include <memory>
#include <string>

namespace Engine::Components
{
class Texture;
// The look of MikuMikuDance models on top of a Material: an outline, a sphere map (a small
// picture of shine or shade that follows the view) and a ramp that shades in steps. Only
// materials that use it have it in their file and their properties. A material's own
// shader can use the two textures and tints for something else.
struct ToonLook
{
    bool used = false;
    glm::vec4 edgeColor { 0.f };
    float edgeWidth = 0.f;
    bool edgeEnabled = false;
    int sphereMode = 0;         // 1 multiplies, 2 adds, 3 lies on the second UV set
    glm::vec4 sphereTint { 1.f };
    std::shared_ptr<Texture> sphereTexture;
    int builtinToon = -1;       // one of the ten ramps that come with MMD, or -1
    glm::vec4 toonTint { 1.f };
    std::shared_ptr<Texture> toonTexture;

    // Nothing in it differs from a material without one.
    bool Neutral() const;
    using Load = std::function<std::shared_ptr<Texture>(const std::string& path)>;
    // Takes what is there; older files have the entries without "toonLook". Nothing is
    // left where "toonLook" is off.
    void Read(const Engine::Serialization::JsonValue& data, const Load& load);
    // Its entries only when it is used, unless everything is asked for.
    void Write(Engine::Serialization::JsonValue& data, bool everything = false) const;
    // The entries Write makes, for the properties panel.
    static const char* const Entries[10];
};
}
