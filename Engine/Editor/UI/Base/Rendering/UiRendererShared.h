#pragma once

#include "Editor/UI/Base/Rendering/UiRenderer.h"
#include <cstring>

// What the renderers of the three graphics APIs have in common.
namespace Engine::Renderers { class DX11EditorRenderer; class DX12EditorRenderer; class VulkanEditorRenderer; }

namespace Engine::Editor
{
struct UiShaderConstants
{
    float surface[2];
    uint32_t fontSize[2];
};

struct UiGeometrySize { size_t vertices = 0, indices = 0; };

inline UiGeometrySize MeasureGeometry(const std::vector<const UiKit::DrawList*>& lists)
{
    UiGeometrySize size;
    for (const UiKit::DrawList* list : lists) { size.vertices += list->Vertices().size(); size.indices += list->Indices().size(); }
    return size;
}

// One vertex and one index buffer for all lists; indices are moved on to their list's vertices, and positions so that
// `origin` is the surface's corner.
inline void WriteGeometry(const std::vector<const UiKit::DrawList*>& lists, void* vertices, void* indices, UiKit::Vec2 origin = {})
{
    auto* vertex = static_cast<UiKit::Vertex*>(vertices);
    auto* index = static_cast<uint32_t*>(indices);
    uint32_t base = 0;
    for (const UiKit::DrawList* list : lists)
    {
        const size_t count = list->Vertices().size();
        if (count && origin.x == 0.f && origin.y == 0.f) std::memcpy(vertex, list->Vertices().data(), count * sizeof(UiKit::Vertex));
        else for (size_t moved = 0; moved < count; ++moved)
        {
            UiKit::Vertex copy = list->Vertices()[moved];
            copy.position = copy.position - origin;
            vertex[moved] = copy;
        }
        for (const uint32_t value : list->Indices()) *index++ = base + value;
        vertex += count;
        base += static_cast<uint32_t>(count);
    }
}

// Calls draw(command, first index, scissor) for what lies on the surface.
template <class Draw>
void ForEachDraw(const std::vector<const UiKit::DrawList*>& lists, UiKit::Vec2 size, Draw&& draw, UiKit::Vec2 origin = {})
{
    uint32_t first = 0;
    for (const UiKit::DrawList* list : lists)
    {
        for (const UiKit::DrawCommand& command : list->Commands())
        {
            const UiKit::Rect clip = UiKit::Rect{ std::round(command.clip.x0), std::round(command.clip.y0), std::round(command.clip.x1),
                std::round(command.clip.y1) }.Offset(origin * -1.f).Intersected({ 0.f, 0.f, size.x, size.y });
            if (command.indexCount && !clip.IsEmpty()) draw(command, first + command.firstIndex, clip);
        }
        first += static_cast<uint32_t>(list->Indices().size());
    }
}

inline bool HasOwnTexture(const UiKit::DrawCommand& command) { return command.texture > UiKit::FontTexture; }

// The glyph image as whole 32-bit words.
inline size_t FontBytes(const UiKit::FontAtlas& fonts) { return (fonts.Pixels().size() + 3u) & ~size_t(3); }

constexpr const char* UiShaderFile = "UiKit/UiKit.hlsl";

std::unique_ptr<IUiRenderer> CreateUiRendererDX11(::Engine::Renderers::DX11EditorRenderer& renderer, std::string& error);
std::unique_ptr<IUiRenderer> CreateUiRendererDX12(::Engine::Renderers::DX12EditorRenderer& renderer, std::string& error);
std::unique_ptr<IUiRenderer> CreateUiRendererVulkan(::Engine::Renderers::VulkanEditorRenderer& renderer, std::string& error);
}
