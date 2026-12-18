#pragma once

#include <string>
#include <vector>

namespace Engine::Model
{
struct SpriteSheetFrame
{
    std::string image;
    float x = 0.f;
    float y = 0.f;
    float width = 0.f;
    float height = 0.f;
    float duration = 0.1f;
    // A name sent to the object's scripts when playback reaches this frame (OnSpriteEvent); empty: none.
    std::string event;
};

struct SpriteSheetAnimation
{
    std::string name;
    bool loop = true;
    std::vector<SpriteSheetFrame> frames;
};
}

