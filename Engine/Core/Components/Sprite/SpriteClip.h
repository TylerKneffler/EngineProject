#pragma once

#include <memory>
#include <vector>

namespace Engine::Core { class Object; }
namespace Engine::Components
{
class Sprite;

// What a sprite is shown inside of (Sprite::clipTo), found once a frame. The renderer draws the
// masks' shapes into the stencil, only looking the sprites up among this frame's.
struct SpriteClip
{
    const Engine::Core::Object* target = nullptr;
    bool inverted = false;      // shown outside the innermost mask instead
    // From the outermost in: a mask can be clipped to another. Each is several sprites together.
    std::vector<std::vector<const Sprite*>> masks;

    bool Same(const SpriteClip* other) const
    { return other && target == other->target && inverted == other->inverted && masks == other->masks; }
    static bool Same(const SpriteClip* one, const SpriteClip* other) { return one ? one->Same(other) : !other; }

    // Null: not clipped, also when its object is gone (said once in the log).
    static std::shared_ptr<const SpriteClip> Of(const Sprite& sprite);
};
}
