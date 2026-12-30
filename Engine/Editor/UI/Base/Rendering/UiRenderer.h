#pragma once

#include "Core/UI/Kit/DrawList.h"
#include "Core/UI/Kit/FontAtlas.h"
#include <memory>
#include <string>

namespace Engine::Renderers { class IEditorRenderer; }

namespace Engine::Editor
{
// A window of the system beside the main one (UiKit::Surface), its client area `rect`.
struct UiWindowTarget
{
    void* window = nullptr;
    UiKit::Rect rect;
    const std::vector<const UiKit::DrawList*>* lists = nullptr;
};

// Draws the toolkit's draw lists on the editor's back buffer, for one graphics API. A texture is the native handle that
// views and previews give the UI (IView::GetUiTextureHandle, IGraphicsTexture::GetUiHandle).
class IUiRenderer
{
public:
    virtual ~IUiRenderer() = default;
    // Inside the editor renderer's frame, with the back buffer bound.
    virtual void Render(const std::vector<const UiKit::DrawList*>& lists, const UiKit::FontAtlas& fonts, UiKit::Vec2 size,
        void* commandBuffer) = 0;
    // After the frame was submitted: draws and presents the other windows, each with a swap chain of its own.
    virtual void RenderWindows(const std::vector<UiWindowTarget>& targets, const UiKit::FontAtlas& fonts) = 0;
    // Before such a window is destroyed.
    virtual void ForgetWindow(void* window) = 0;
};

// Null, with the reason in `error`, for an unknown renderer or when the shader does not compile.
std::unique_ptr<IUiRenderer> CreateUiRenderer(::Engine::Renderers::IEditorRenderer& renderer, std::string& error);
}
