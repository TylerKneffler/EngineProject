#include "pch.h"
#include "Engine/Editor/Core/Mesh/MaterialMerge.h"
#include "Engine/Editor/Core/Paint/PngPaintWriter.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Serialization/Json.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>

namespace Engine::Editor
{
namespace
{
using Engine::Components::Material;
using Engine::Components::Texture;
using Vertex = Engine::Components::Mesh::Vertex;

enum Slot { BaseColor = 0, MetalRough = 1, Normal = 2, Occlusion = 3, Emissive = 4, SlotCount = 5 };
const char* const SlotNames[SlotCount] = { "baseColor", "metalRough", "normal", "occlusion", "emissive" };

const std::shared_ptr<Texture>& SlotTexture(const Material& material, int slot)
{
    switch (slot)
    {
    case BaseColor: return material.baseColorTexture;
    case MetalRough: return material.metallicRoughnessTexture;
    case Normal: return material.normalTexture;
    case Occlusion: return material.occlusionTexture;
    default: return material.emissiveTexture;
    }
}

bool Supported(const Material& material)
{
    return material.shader.empty() && !material.interiorEnabled && !material.heightTexture &&
        !material.sphereTexture && !material.toonTexture && !material.subsurfaceThicknessTexture &&
        !(material.triplanarScale > 0.f) && material.baseColorUvSet == 0 && material.metallicRoughnessUvSet == 0 &&
        material.normalUvSet == 0 && material.occlusionUvSet == 0 && material.emissiveUvSet == 0;
}

// A decoded texture as RGBA8 (HDR clamped), sampled bilinear with wrap.
struct Image
{
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
    bool Load(const std::shared_ptr<Texture>& texture, bool srgb)
    {
        if (!texture || texture->GetFilePath().empty()) return false;
        const auto decoded = Texture::DecodeDetached(texture->GetFilePath(), srgb);
        if (!decoded) return false;
        const auto& pixels = decoded->GetPixels();
        width = static_cast<int>(decoded->GetWidth());
        height = static_cast<int>(decoded->GetHeight());
        if (width <= 0 || height <= 0) return false;
        const size_t count = static_cast<size_t>(width) * height;
        if (pixels.size() == count * 4) rgba = pixels;
        else if (pixels.size() == count * 16)   // RGBA32F
        {
            rgba.resize(count * 4);
            const auto* values = reinterpret_cast<const float*>(pixels.data());
            for (size_t i = 0; i < count * 4; ++i)
                rgba[i] = static_cast<uint8_t>(std::clamp(values[i], 0.f, 1.f) * 255.f + .5f);
        }
        else return false;
        return true;
    }
    glm::vec4 Texel(int x, int y) const
    {
        x = ((x % width) + width) % width;
        y = ((y % height) + height) % height;
        const uint8_t* p = &rgba[(static_cast<size_t>(y) * width + x) * 4];
        return glm::vec4(p[0], p[1], p[2], p[3]) / 255.f;
    }
    // uv in texture space (repeating); rows run down with v.
    glm::vec4 Sample(glm::vec2 uv) const
    {
        const float x = uv.x * width - .5f, y = uv.y * height - .5f;
        const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
        const float fx = x - x0, fy = y - y0;
        return glm::mix(glm::mix(Texel(x0, y0), Texel(x0 + 1, y0), fx),
            glm::mix(Texel(x0, y0 + 1), Texel(x0 + 1, y0 + 1), fx), fy);
    }
};

// The value a slot's texel takes (the texture's, or 1 without one) times the
// material's factors for that slot.
glm::vec4 Factored(const Material& material, int slot, const glm::vec4& texel, bool hasTexture, float emissiveScale)
{
    switch (slot)
    {
    case BaseColor:
        return glm::vec4(material.diffuseColor, material.baseColorAlpha) *
            (hasTexture ? texel * glm::vec4(material.baseColorTextureTint, material.baseColorTextureTintAlpha) : glm::vec4(1.f));
    case MetalRough:
        // glTF: roughness in green, metallic in blue.
        return glm::vec4(hasTexture ? texel.r : 1.f, material.roughnessFactor * (hasTexture ? texel.g : 1.f),
            material.metallicFactor * (hasTexture ? texel.b : 1.f), 1.f);
    case Normal: return hasTexture ? texel : glm::vec4(.5f, .5f, 1.f, 1.f);
    case Occlusion: return hasTexture ? texel : glm::vec4(1.f);
    default:
        return glm::vec4(material.emissiveColor / emissiveScale, 1.f) * (hasTexture ? glm::vec4(glm::vec3(texel), 1.f) : glm::vec4(1.f));
    }
}

struct Cell
{
    int width = 4, height = 4;   // inside the padding
    int x = 0, y = 0;            // the padded cell's corner in the atlas
    glm::vec2 uvMin{0.f}, uvSize{1.f};
};

// Shelf packing of padded cells into width x height; false if they do not fit.
bool Pack(std::vector<Cell>& cells, int padding, int width, int height)
{
    std::vector<size_t> order(cells.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return cells[a].height > cells[b].height; });
    int x = 0, y = 0, shelf = 0;
    for (const size_t i : order)
    {
        const int w = cells[i].width + 2 * padding, h = cells[i].height + 2 * padding;
        if (w > width) return false;
        if (x + w > width) { x = 0; y += shelf; shelf = 0; }
        if (y + h > height) return false;
        cells[i].x = x;
        cells[i].y = y;
        x += w;
        shelf = std::max(shelf, h);
    }
    return true;
}
}

std::string MaterialMergeKey(const Material& material)
{
    if (!Supported(material))
        return "own|" + material.GetFilePath() + "|" + Engine::Serialization::JsonWriteCompact(material.Serialize());
    // Everything but what merging folds: a copy with those reset.
    Material normalized;
    normalized.CopyResolvedStateFrom(material);
    normalized.diffuseColor = glm::vec3(1.f);
    normalized.baseColorAlpha = 1.f;
    normalized.baseColorTextureTint = glm::vec3(1.f);
    normalized.baseColorTextureTintAlpha = 1.f;
    normalized.metallicFactor = 0.f;
    normalized.roughnessFactor = 1.f;
    normalized.emissiveColor = glm::vec3(0.f);
    normalized.useVertexColors = true;
    normalized.baseColorTexture.reset();
    normalized.metallicRoughnessTexture.reset();
    normalized.normalTexture.reset();
    normalized.occlusionTexture.reset();
    normalized.emissiveTexture.reset();
    auto key = normalized.Serialize();
    key.Erase("materialAsset");
    return "merge|" + Engine::Serialization::JsonWriteCompact(key);
}

MaterialMergeResult MergeMaterials(const std::vector<MaterialMergeMember>& members,
    const MaterialMergeOptions& options, const std::filesystem::path& folder, const std::string& stem)
{
    MaterialMergeResult result;
    if (members.size() < 2) { result.error = "fewer than two materials"; return result; }
    result.remaps.resize(members.size());
    bool anyTexture = false;
    std::array<bool, SlotCount> slotUsed{};
    for (const auto& member : members)
        for (int slot = 0; slot < SlotCount; ++slot)
            if (SlotTexture(*member.material, slot)) { anyTexture = true; slotUsed[slot] = true; }

    // No textures and the same metal, roughness and emission: the colours
    // fold into the vertices.
    const Material& first = *members.front().material;
    bool sameFactors = true;
    for (const auto& member : members)
        sameFactors &= member.material->metallicFactor == first.metallicFactor &&
            member.material->roughnessFactor == first.roughnessFactor &&
            member.material->emissiveColor == first.emissiveColor;
    if (!anyTexture && sameFactors)
    {
        for (size_t i = 0; i < members.size(); ++i)
        {
            const Material& material = *members[i].material;
            result.remaps[i].colorScale = glm::vec4(material.diffuseColor, material.baseColorAlpha);
            result.remaps[i].replaceColor = !material.useVertexColors;
        }
        result.merged = true;
        return result;
    }

    // An atlas: the base colour always; the other slots when a member has a
    // texture there or their factors differ.
    slotUsed[BaseColor] = true;
    for (const auto& member : members)
    {
        if (member.material->metallicFactor != first.metallicFactor ||
            member.material->roughnessFactor != first.roughnessFactor) slotUsed[MetalRough] = true;
        if (member.material->emissiveColor != first.emissiveColor) slotUsed[Emissive] = true;
    }
    float emissiveScale = 1.f;
    if (slotUsed[Emissive])
        for (const auto& member : members)
            emissiveScale = std::max({ emissiveScale, member.material->emissiveColor.r,
                member.material->emissiveColor.g, member.material->emissiveColor.b });

    // Each member's cell: the uv range its vertices cover, at its textures' resolution.
    std::vector<Cell> cells(members.size());
    std::vector<std::array<Image, SlotCount>> images(members.size());
    for (size_t i = 0; i < members.size(); ++i)
    {
        glm::vec2 low(std::numeric_limits<float>::max()), high(-std::numeric_limits<float>::max());
        for (const auto* list : members[i].vertices)
            for (const Vertex& vertex : *list)
            {
                low = glm::min(low, glm::vec2(vertex.uv[0], vertex.uv[1]));
                high = glm::max(high, glm::vec2(vertex.uv[0], vertex.uv[1]));
            }
        if (low.x > high.x) { low = glm::vec2(0.f); high = glm::vec2(1.f); }
        int texelsX = 4, texelsY = 4;
        for (int slot = 0; slot < SlotCount; ++slot)
            if (slotUsed[slot] && images[i][slot].Load(SlotTexture(*members[i].material, slot), slot == BaseColor || slot == Emissive))
            {
                texelsX = std::max(texelsX, images[i][slot].width);
                texelsY = std::max(texelsY, images[i][slot].height);
            }
        const bool textured = std::any_of(images[i].begin(), images[i].end(), [](const Image& image) { return image.width > 0; });
        Cell& cell = cells[i];
        cell.uvMin = low;
        cell.uvSize = glm::max(high - low, glm::vec2(1.e-4f));
        // Textured: as many texels as its uv range covers; constant: a few.
        cell.width = textured ? std::clamp(static_cast<int>(std::ceil(cell.uvSize.x * texelsX)), 4, options.maxCellSize) : 4;
        cell.height = textured ? std::clamp(static_cast<int>(std::ceil(cell.uvSize.y * texelsY)), 4, options.maxCellSize) : 4;
    }
    // The smallest power-of-two atlas they fit, scaled down until they do.
    int width = 0, height = 0;
    for (int attempt = 0; attempt < 24; ++attempt)
    {
        size_t area = 0;
        for (const Cell& cell : cells)
            area += static_cast<size_t>(cell.width + 2 * options.padding) * (cell.height + 2 * options.padding);
        width = 64;
        while (static_cast<size_t>(width) * width < area && width < options.maxAtlasSize) width *= 2;
        height = width;
        bool packed = false;
        for (int tries = 0; tries < 3 && !packed; ++tries)
        {
            packed = Pack(cells, options.padding, width, height);
            if (!packed && width < options.maxAtlasSize) { width *= 2; height = width; }
        }
        if (packed) break;
        for (Cell& cell : cells)
        {
            cell.width = std::max(4, cell.width * 3 / 4);
            cell.height = std::max(4, cell.height * 3 / 4);
        }
        if (attempt == 23) { result.error = "the materials do not fit one atlas"; return result; }
    }
    result.atlasWidth = width;
    result.atlasHeight = height;

    // The atlases.
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    for (int slot = 0; slot < SlotCount; ++slot)
    {
        if (!slotUsed[slot]) continue;
        std::vector<uint8_t> atlas(static_cast<size_t>(width) * height * 4, 0);
        for (size_t i = 0; i < members.size(); ++i)
        {
            const Cell& cell = cells[i];
            const Image& image = images[i][slot];
            const bool hasTexture = image.width > 0;
            const int padded = options.padding;
            for (int y = -padded; y < cell.height + padded; ++y)
                for (int x = -padded; x < cell.width + padded; ++x)
                {
                    // The padding repeats the cell's edge (clamped uv).
                    const glm::vec2 local((std::clamp(x, 0, cell.width - 1) + .5f) / cell.width,
                        (std::clamp(y, 0, cell.height - 1) + .5f) / cell.height);
                    const glm::vec2 uv = cell.uvMin + local * cell.uvSize;
                    const glm::vec4 texel = hasTexture ? image.Sample(uv) : glm::vec4(1.f);
                    const glm::vec4 value = glm::clamp(Factored(*members[i].material, slot, texel, hasTexture, emissiveScale),
                        glm::vec4(0.f), glm::vec4(1.f));
                    uint8_t* out = &atlas[(static_cast<size_t>(cell.y + padded + y) * width + (cell.x + padded + x)) * 4];
                    for (int c = 0; c < 4; ++c) out[c] = static_cast<uint8_t>(value[c] * 255.f + .5f);
                }
        }
        const auto path = folder / (stem + "_" + SlotNames[slot] + ".png");
        std::string writeError;
        if (!Paint::SavePng(path, static_cast<uint32_t>(width), static_cast<uint32_t>(height), atlas, writeError))
        { result.error = "cannot write " + path.string() + ": " + writeError; return result; }
        Texture::Invalidate(path.string());
        result.textures[slot] = path;
    }
    if (slotUsed[Emissive]) result.emissiveColor = glm::vec3(emissiveScale);
    for (size_t i = 0; i < members.size(); ++i)
    {
        const Cell& cell = cells[i];
        auto& remap = result.remaps[i];
        remap.remapUv = true;
        remap.sourceMin = cell.uvMin;
        remap.sourceSize = cell.uvSize;
        remap.cellMin = glm::vec2(static_cast<float>(cell.x + options.padding) / width,
            static_cast<float>(cell.y + options.padding) / height);
        remap.cellSize = glm::vec2(static_cast<float>(cell.width) / width, static_cast<float>(cell.height) / height);
        // The merged material draws vertex colours: white where they were off.
        remap.replaceColor = !members[i].material->useVertexColors;
    }
    result.merged = true;
    return result;
}

void ApplyMaterialRemap(const MaterialMergeResult::Remap& remap, std::vector<Vertex>& vertices)
{
    for (Vertex& vertex : vertices)
    {
        if (remap.remapUv)
        {
            const glm::vec2 local = (glm::vec2(vertex.uv[0], vertex.uv[1]) - remap.sourceMin) / remap.sourceSize;
            const glm::vec2 uv = remap.cellMin + glm::clamp(local, glm::vec2(0.f), glm::vec2(1.f)) * remap.cellSize;
            vertex.uv[0] = uv.x;
            vertex.uv[1] = uv.y;
            vertex.uvChannels[0][0] = uv.x;
            vertex.uvChannels[0][1] = uv.y;
        }
        for (int c = 0; c < 4; ++c)
            vertex.color[c] = remap.replaceColor ? remap.colorScale[c] : vertex.color[c] * remap.colorScale[c];
    }
}

void ApplyMergedMaterial(Material& material, const MaterialMergeResult& result,
    const std::array<std::string, 5>& portableTextures)
{
    const bool atlas = !portableTextures[BaseColor].empty();
    material.diffuseColor = glm::vec3(1.f);
    material.baseColorAlpha = 1.f;
    material.useVertexColors = true;
    if (!atlas) return;
    material.baseColorTextureTint = glm::vec3(1.f);
    material.baseColorTextureTintAlpha = 1.f;
    material.SetBaseColorTexture(portableTextures[BaseColor]);
    if (!portableTextures[MetalRough].empty())
    {
        material.metallicFactor = 1.f;
        material.roughnessFactor = 1.f;
        material.SetMetallicRoughnessTexture(portableTextures[MetalRough]);
    }
    if (!portableTextures[Normal].empty()) material.SetNormalTexture(portableTextures[Normal]);
    if (!portableTextures[Occlusion].empty()) material.SetOcclusionTexture(portableTextures[Occlusion]);
    if (!portableTextures[Emissive].empty())
    {
        material.emissiveColor = result.emissiveColor;
        material.SetEmissiveTexture(portableTextures[Emissive]);
    }
}
}
