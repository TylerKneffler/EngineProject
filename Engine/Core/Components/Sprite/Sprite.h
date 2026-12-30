#pragma once

#include "Core/Component.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Rendering/Sprites/SpriteSheetAsset.h"
#include <array>
#include <memory>

namespace Engine::Components
{
class Texture;
class SpriteAnimationManager;
class SpriteWarp;

// Sprite is rendering-only. It shows its own image (or one frame of a sheet);
// without one, the current frame of a SpriteAnimationManager, which owns
// playback and clip selection.
//
// In a 2D scene the sorting layer comes first (meshes are layer 0), then the
// nearer object, the one with the lower Z, is in front; at the same Z the later
// one in the hierarchy.
class Sprite : public Engine::Core::Component
{
public:
    // No per-frame callback: keeps its owner out of the update loop.
    bool RequiresUpdate() const override { return false; }
    using Vertex = Engine::Model::AnimationVertex;
    using IGraphicsBuffer = Engine::Graphics::IGraphicsBuffer;

    struct RenderData
    {
        IGraphicsBuffer* vertexBuffer = nullptr;
        uint32_t vertexCount = 6;           // more when a SpriteWarp bends it
        const Texture* texture = nullptr;
        glm::vec4 uvRect{ 0.f, 0.f, 1.f, 1.f };
        glm::vec2 worldSize{ 1.f, 1.f };
        glm::vec2 pivotOffset{ 0.f, 0.f }; // the quad's centre from the object's origin
        // For Sprite.hlsl: flags (ShaderFlags), the smallest mip without neighbouring frames.
        glm::vec4 parameters{ 0.f };
        glm::vec4 border{ 0.f };  // left, top, right, bottom, in image pixels
        glm::vec4 pixels{ 1.f };  // the size drawn and the frame's size, in image pixels
        int blend = 0;            // BlendMode
        const Texture* normalTexture = nullptr;   // normalMap, loaded
        bool lit = true;
    };
    // As drawing programs have them. From Screen on the shader works out the colour from the picture below, which is
    // copied for each such sprite; without that copy (multisampling) they are drawn as Alpha.
    enum class BlendMode { Alpha, Additive, Multiply, Premultiplied, Screen, Overlay, SoftLight, HardLight, Darken, Lighten, ColorDodge, ColorBurn, Difference, Count };
    static constexpr BlendMode FirstOverPicture = BlendMode::Screen;
    static constexpr const char* BlendNames[] { "Alpha", "Additive", "Multiply", "Premultiplied", "Screen", "Overlay", "Soft Light", "Hard Light", "Darken", "Lighten", "Color Dodge", "Color Burn", "Difference" };
    static int BlendIndex(const std::string& name);     // Alpha for one it does not know
    // Sprite.hlsl reads these.
    enum ShaderFlags { NearestFilter = 1, FlippedX = 2, FlippedY = 4, TiledMiddle = 8 };

    Sprite();

    // An image, or a .spritesheet of which one frame is shown. Empty: the animation manager's frame.
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite")
    std::string image;
    // Which animation of the sheet (empty: its first) and which frame of that.
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite")
    std::string sheetAnimation;
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite", ClampMin = "0")
    int sheetFrame = 0;
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite")
    std::string animationManager = "SpriteAnimationManager";
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite")
    ComponentReference animationManagerReference { "SpriteAnimationManager" };
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite")
    int sortingLayer = 0;
    // A named sorting layer of the project (Preferences > Layers); its order replaces sortingLayer.
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite")
    std::string sortingLayerName;
    // sortingLayerName's order, or sortingLayer without one.
    int GetSortingOrder() const;
    // 2D lights (Light2D): lit by them once the scene has one; off draws it as it is (UI, glowing things).
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite | Lighting")
    bool lit = true;
    // A normal map with the image's layout (tangent space: +X right, +Y up), for 2D lights.
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite | Lighting")
    std::string normalMap;
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite", ClampMin = "0.01")
    float pixelsPerUnit = 100.f;
    // Smooth, or Nearest: hard pixels, for pixel art.
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite")
    std::string filter = "Smooth";
    // One of BlendNames.
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite")
    std::string blend = "Alpha";
    // Shown only inside another object: where its sprites and those below it are, as opaque as their images are.
    // Their Alpha does not count, so a mask can be invisible, and a mask can be clipped itself (SpriteClip).
    // Of several objects with the name, the one nearest in the hierarchy.
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite | Clip")
    ComponentReference clipTo { "Transform" };
    // Shown only outside of it instead.
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite | Clip")
    bool clipInverted = false;
    // Null clears it.
    void SetClip(const Engine::Core::Object* mask, bool inverted = false);
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite | Shape")
    bool flipX = false;
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite | Shape")
    bool flipY = false;
    // The point of the image at the object's position: 0,0 bottom left, 1,1 top right.
    // Flipping mirrors the sprite about it.
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite | Shape")
    float pivotX = 0.5f;
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite | Shape")
    float pivotY = 0.5f;
    // Simple: the image's own size. Sliced: width x height, the corners keep their size and
    // the rest stretches. Tiled: the same, but the rest repeats.
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite | Shape")
    std::string drawMode = "Simple";
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite | Shape", ClampMin = "0.0")
    float width = 1.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite | Shape", ClampMin = "0.0")
    float height = 1.f;
    // The edges that keep their size in Sliced and Tiled, in image pixels.
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite | Shape", ClampMin = "0.0")
    float borderLeft = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite | Shape", ClampMin = "0.0")
    float borderTop = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite | Shape", ClampMin = "0.0")
    float borderRight = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite | Shape", ClampMin = "0.0")
    float borderBottom = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite | Color")
    glm::vec3 tint { 1.f, 1.f, 1.f };
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite | Color")
    float alpha = 1.f;

    void Deserialize(const JsonValue& value) override;
    void OnAfterDeserialize(IGraphicsProvider* graphicsProvider) override;
    void PrepareGraphicsResources(IGraphicsProvider* graphicsProvider) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
    void SetAnimationManager(SpriteAnimationManager* manager);
    // Shows an image or a .spritesheet instead of an animation.
    void SetImage(const std::string& path);
    // Shows a texture made in memory (SpriteText's letters) instead of `image` or an animation; null goes
    // back to those. Not saved: whoever made it sets it again after loading.
    void SetGeneratedTexture(std::shared_ptr<Texture> texture);
    bool HasGeneratedTexture() const { return m_generatedTexture != nullptr; }
    // Resolves the image or the animation manager's frame once and captures
    // everything the renderer needs for this snapshot.
    bool PrepareRenderData(IGraphicsProvider* graphicsProvider, RenderData& data);
    bool Prepare(IGraphicsProvider* graphicsProvider);
    bool IsReady() const;
    // Transient editor-stage visibility; never serialized into the asset.
    bool IsEditorVisible() const { return m_editorVisible; }
    void SetEditorVisible(bool visible) { m_editorVisible = visible; }
    IGraphicsBuffer* GetGraphicsBuffer() const { return m_vertexBuffer.get(); }
    uint32_t GetVertexCount() const { return 6; }
    uint32_t GetVertexStride() const { return sizeof(Vertex); }
    glm::vec4 GetUvRect() const;
    glm::vec2 GetWorldSize() const;
    // The centre of the drawn rectangle from the object's origin, before its transform.
    glm::vec2 GetPivotOffset() const;
    const Texture* GetTexture() const;

private:
    // What is shown: a texture and the part of it. A null texture: nothing yet.
    struct Source
    {
        const Texture* texture = nullptr;
        const Engine::Model::SpriteSheetFrame* frame = nullptr; // null: the whole texture
        glm::vec2 FrameSize() const;
    };
    SpriteAnimationManager* ResolveAnimationManager() const;
    void LoadImageSource();
    const Engine::Model::SpriteSheetFrame* SelectedSheetFrame() const;
    Source ResolveSource() const;
    bool DrawsOwnSize() const { return drawMode == "Sliced" || drawMode == "Tiled"; }
    glm::vec2 WorldSize(const Source& source) const;

    mutable SpriteAnimationManager* m_animationManager = nullptr;
    bool m_editorVisible = true;
    // Shared, so a recorded frame that draws it keeps it (GraphicsCommandPacket::TrackBuffer): with the pipelined
    // frame the sprite can be removed before that frame is submitted.
    std::shared_ptr<IGraphicsBuffer> m_vertexBuffer;
    // Bent by the SpriteWarp on the same object: its triangles, for this form of it.
    // The last few stay, because recorded frames may still draw them.
    std::array<std::shared_ptr<IGraphicsBuffer>, 8> m_warpedBuffers;
    size_t m_warpedBuffer = 0;
    const SpriteWarp* m_warp = nullptr;
    uint64_t m_warpForm = 0;
    uint32_t m_warpedVertices = 0;
    std::string m_loadedImage;        // the `image` that m_sheet or m_imageTexture holds
    std::string m_loadedTexturePath;  // m_imageTexture's file
    std::string m_resolvedImageFor, m_resolvedImage;  // image, and its resolved file path
    Engine::Rendering::SpriteSheetAsset m_sheet;
    std::shared_ptr<Texture> m_imageTexture;
    std::shared_ptr<Texture> m_generatedTexture;   // SetGeneratedTexture
    std::string m_loadedNormalMap;
    std::shared_ptr<Texture> m_normalTexture;
};
}

