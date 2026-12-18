#pragma once

#include "Core/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <glm/glm.hpp>
#include <memory>
#include <string>

namespace Engine::Components
{
class Texture;

// Draws a texture inside the rect supplied by UIObject.
class UIImage final : public Engine::Core::Component
{
public:
    UIImage();

    PROPERTY(Inspector, EditAnywhere, Category = "UI | Image")
    std::string sourcePath;
    // Fill stretches to the rect, Contain letterboxes, Cover crops, Native
    // uses the texture's pixel dimensions.
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Image")
    std::string fitMode = "Fill";
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Image")
    glm::vec3 color { 1.f };
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Image", Range = "0, 1")
    float alpha = 1.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Image", Range = "0, 1")
    float fillAmount = 1.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Image")
    std::string fillDirection = "LeftToRight";
    // Smooth, or Nearest: each texel a hard square, for pixel art.
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Image")
    std::string filter = "Smooth";
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Image")
    bool flipX = false;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Image")
    bool flipY = false;
    // Atlas: the part of the image drawn, in image pixels from its top left (Source Width 0: the whole image).
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Image | Atlas", ClampMin = "0")
    float sourceX = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Image | Atlas", ClampMin = "0")
    float sourceY = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Image | Atlas", ClampMin = "0")
    float sourceWidth = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Image | Atlas", ClampMin = "0")
    float sourceHeight = 0.f;
    // 9-slice: borders in image pixels that keep their size (times Slice Scale, canvas units per pixel) while the
    // middle stretches. All 0: no slicing.
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Image | 9-Slice", ClampMin = "0")
    float sliceLeft = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Image | 9-Slice", ClampMin = "0")
    float sliceTop = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Image | 9-Slice", ClampMin = "0")
    float sliceRight = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Image | 9-Slice", ClampMin = "0")
    float sliceBottom = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Image | 9-Slice", ClampMin = "0")
    float sliceScale = 1.f;
    bool Sliced() const { return sliceLeft > 0.f || sliceTop > 0.f || sliceRight > 0.f || sliceBottom > 0.f; }

    void Deserialize(const JsonValue& value) override;
    void OnAfterDeserialize(IGraphicsProvider* graphicsProvider) override;
    void PrepareGraphicsResources(IGraphicsProvider* graphicsProvider) override;
    bool Prepare(IGraphicsProvider* graphicsProvider);
    const Texture* GetTexture() const { return m_texture.get(); }

private:
    std::shared_ptr<Texture> m_texture;
    std::string m_loadedPath;
};
}
