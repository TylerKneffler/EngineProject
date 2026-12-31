#pragma once

#include "Core/Model/UIData.h"
#include <glm/glm.hpp>

namespace Engine::UI
{
// The parts of the picture at its edges that a phone's notch, rounded corners or
// system bars cover, as fractions of its width and height. Zero on a PC.
struct SafeAreaInsets { float left = 0.f, top = 0.f, right = 0.f, bottom = 0.f; };

// The window sets them (any thread). ENGINE_SAFE_AREA=left,top,right,bottom
// (fractions) overrides them, to try a phone's on a PC.
void SetSafeAreaInsets(const SafeAreaInsets& insets);
SafeAreaInsets GetSafeAreaInsets();
// What is left of a canvas of this size (UIObject::keepInSafeArea).
Engine::Model::UIRect SafeCanvasRect(const glm::vec2& canvasSize);
}
