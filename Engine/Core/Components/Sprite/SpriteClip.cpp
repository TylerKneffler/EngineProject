#include "Core/Components/Sprite/SpriteClip.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Transform.h"
#include "Core/Diagnostics/EngineLog.h"
#include "Core/Scene/Object.h"
#include <algorithm>
#include <functional>

namespace Engine::Components
{
namespace
{
constexpr size_t MostMasks = 8;     // one in another; also ends a circle

const Engine::Core::Object* Named(const Engine::Core::Object& object, const std::string& name, const Engine::Core::Object* skip)
{
    if (&object == skip) return nullptr;
    if (object.name == name) return &object;
    for (const auto* child : object.Children)
        if (const auto* found = child ? Named(*child, name, skip) : nullptr) return found;
    return nullptr;
}

bool Within(const Engine::Core::Object* object, const Engine::Core::Object* group)
{
    while (object && object != group) object = object->Parent;
    return object != nullptr;
}

const Engine::Core::Object* TargetOf(const Sprite& sprite)
{
    if (!sprite.Owner || !sprite.clipTo.IsAssigned()) return nullptr;
    // The nearest one of that name: of two characters from one prefab, each has its own eyes.
    const auto* saved = Engine::Core::ResolveComponentReference<Transform>(sprite.Owner, sprite.clipTo);
    const Engine::Core::Object* searched = nullptr;
    for (const auto* above = sprite.Owner; above; searched = above, above = above->Parent)
        if (const auto* found = Named(*above, sprite.clipTo.objectName, searched); found && found != sprite.Owner)
            // Two of that name there: the one that was chosen.
            return saved && saved->Owner->name == sprite.clipTo.objectName && saved->Owner != sprite.Owner && Within(saved->Owner, above) ? saved->Owner : found;
    if (saved) return saved->Owner;
    Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, "sprite-clip:" + sprite.Owner->name + "#" + sprite.clipTo.objectName,
        "[Sprite] " + sprite.Owner->name + " is clipped to '" + sprite.clipTo.objectName + "', which is not in the scene; it is shown whole");
    return nullptr;
}
}

std::shared_ptr<const SpriteClip> SpriteClip::Of(const Sprite& sprite)
{
    const auto* target = TargetOf(sprite);
    if (!target) return nullptr;
    auto clip = std::make_shared<SpriteClip>();
    clip->target = target;
    clip->inverted = sprite.clipInverted;
    while (target && clip->masks.size() < MostMasks)
    {
        auto& mask = clip->masks.emplace_back();
        const Engine::Core::Object* outer = nullptr;
        bool same = true;       // all of the mask is clipped to one other thing
        const std::function<void(const Engine::Core::Object&)> visit = [&](const Engine::Core::Object& object)
        {
            if (auto* part = object.GetComponent<Sprite>(); part && part != &sprite)
            {
                // An inverted mask of a mask would need more than counting.
                const auto* own = part->clipInverted ? nullptr : TargetOf(*part);
                // What is clipped to another part of this mask adds nothing to it.
                if (!own || !Within(own, target))
                {
                    same = same && (mask.empty() || own == outer);
                    outer = own;
                    mask.push_back(part);
                }
            }
            for (const auto* child : object.Children) if (child) visit(*child);
        };
        visit(*target);
        target = same ? outer : nullptr;
    }
    std::reverse(clip->masks.begin(), clip->masks.end());
    return clip;
}
}
