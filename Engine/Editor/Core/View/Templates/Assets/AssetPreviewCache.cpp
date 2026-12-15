#include "Editor/Core/View/Templates/Assets/AssetPreviewCache.h"
#include "Editor/Core/Paint/BrushPreset.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Graphics/IGraphicsTexture.h"
#include "Core/Memory/CacheStore.h"
#include "Core/Threading/JobScheduler.h"
#include <atomic>
#include "Core/Model/Animation/RigAsset.h"
#include "Core/Serialization/Json.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <regex>
#include <vector>
#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

namespace Engine::Editor
{
namespace
{
constexpr uint32_t PreviewSize = 128;
// Shared across preview clients; jobs capture paths and owned CPU data only.
const auto PreviewJobs=std::make_shared<std::atomic<unsigned>>(0);
constexpr float Pi = 3.14159265358979323846f;
constexpr uint32_t ScenePreviewMagic = 0x56525053; // "SPRV"

std::vector<uint8_t> MakeBrushPreview(const Paint::BrushPreset& brush)
{
    std::vector<uint8_t> pixels(PreviewSize * PreviewSize * 4, 255);
    auto tip = brush.tipPath.empty() ? nullptr :
        Engine::Components::Texture::DecodeDetached(brush.tipPath, false);
    const bool hasTip = tip && tip->Load() && tip->GetWidth() &&
        tip->GetHeight() && tip->GetPixels().size() >=
            static_cast<size_t>(tip->GetWidth()) * tip->GetHeight() * 4;
    bool tipUsesLuminance = hasTip;
    if (hasTip)
        for (size_t alpha = 3;
            alpha < static_cast<size_t>(tip->GetWidth()) * tip->GetHeight() * 4;
            alpha += 4)
            if (tip->GetPixels()[alpha] != 255)
            { tipUsesLuminance = false; break; }
    for (uint32_t y = 0; y < PreviewSize; ++y)
    for (uint32_t x = 0; x < PreviewSize; ++x)
    {
        const float px = (x + .5f - PreviewSize * .5f) /
            (PreviewSize * .43f);
        const float py = (y + .5f - PreviewSize * .5f) /
            (PreviewSize * .43f);
        const float angle = brush.rotation * .01745329252f;
        const float rotatedX = px * std::cos(angle) + py * std::sin(angle);
        const float rotatedY = py * std::cos(angle) - px * std::sin(angle);
        const float distance = brush.shape == 1 ?
            std::max(std::abs(rotatedX), std::abs(rotatedY)) :
            std::hypot(px, py);
        const float hardness = std::clamp(brush.hardness, 0.f, 1.f);
        float amount = distance <= hardness ? 1.f :
            distance >= 1.f || hardness >= 1.f ? 0.f :
            (1.f - distance) / (1.f - hardness);
        if (brush.falloff == 0) amount = distance <= hardness ? 1.f : 0.f;
        else if (brush.falloff == 2)
            amount = amount * amount * (3.f - 2.f * amount);
        if (hasTip && distance <= 1.f)
        {
            const uint32_t tx = std::min(tip->GetWidth() - 1,
                static_cast<uint32_t>(std::clamp(px * .5f + .5f, 0.f, 1.f) *
                    tip->GetWidth()));
            const uint32_t ty = std::min(tip->GetHeight() - 1,
                static_cast<uint32_t>(std::clamp(py * .5f + .5f, 0.f, 1.f) *
                    tip->GetHeight()));
            const size_t offset = (static_cast<size_t>(ty) *
                tip->GetWidth() + tx) * 4;
            const auto& tipPixels = tip->GetPixels();
            amount *= tipUsesLuminance ?
                1.f - (tipPixels[offset] + tipPixels[offset + 1] +
                    tipPixels[offset + 2]) / 765.f :
                tipPixels[offset + 3] / 255.f;
        }
        const uint8_t value = static_cast<uint8_t>(std::lround(
            62.f + 180.f * amount));
        const size_t pixel = (static_cast<size_t>(y) * PreviewSize + x) * 4;
        pixels[pixel] = pixels[pixel + 1] = pixels[pixel + 2] = value;
    }
    return pixels;
}

std::filesystem::path ScenePreviewPath(const std::string& scenePath)
{
    const std::filesystem::path scene(scenePath);
    return scene.parent_path() /
        ("." + scene.filename().string() + ".preview");
}

std::string Extension(const std::string& path)
{
    std::string extension = std::filesystem::path(path).extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
        [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
    return extension;
}

float SrgbToLinear(uint8_t value)
{
    const float color = value / 255.f;
    return color <= 0.04045f
        ? color / 12.92f
        : std::pow((color + 0.055f) / 1.055f, 2.4f);
}

uint8_t LinearToSrgb(float value)
{
    value = std::clamp(value, 0.f, 1.f);
    const float encoded = value <= 0.0031308f
        ? value * 12.92f
        : 1.055f * std::pow(value, 1.f / 2.4f) - 0.055f;
    return static_cast<uint8_t>(std::clamp(encoded * 255.f + 0.5f, 0.f, 255.f));
}

glm::vec3 ToneMap(glm::vec3 color)
{
    color = glm::max(color, glm::vec3(0.f));
    return color / (glm::vec3(1.f) + color);
}

void StorePixel(std::vector<uint8_t>& pixels, uint32_t x, uint32_t y,
    glm::vec3 color, uint8_t alpha = 255)
{
    color = ToneMap(color);
    const size_t index = (static_cast<size_t>(y) * PreviewSize + x) * 4;
    pixels[index] = LinearToSrgb(color.r);
    pixels[index + 1] = LinearToSrgb(color.g);
    pixels[index + 2] = LinearToSrgb(color.b);
    pixels[index + 3] = alpha;
}

glm::vec3 SampleEnvironment(const Engine::Components::Texture& texture,
    glm::vec3 direction)
{
    direction = glm::normalize(direction);
    float u = 0.5f + std::atan2(direction.z, direction.x) / (2.f * Pi);
    const float v = std::acos(std::clamp(direction.y, -1.f, 1.f)) / Pi;
    u -= std::floor(u);
    const uint32_t x = std::min(texture.GetWidth() - 1,
        static_cast<uint32_t>(u * texture.GetWidth()));
    const uint32_t y = std::min(texture.GetHeight() - 1,
        static_cast<uint32_t>(v * texture.GetHeight()));
    const size_t pixel = static_cast<size_t>(y) * texture.GetWidth() + x;
    const auto& pixels = texture.GetPixels();
    if (texture.GetFormat() == Engine::Graphics::GraphicsTextureFormat::Rgba32Float)
    {
        glm::vec3 value{};
        std::memcpy(&value.r, pixels.data() + pixel * 16, sizeof(float));
        std::memcpy(&value.g, pixels.data() + pixel * 16 + 4, sizeof(float));
        std::memcpy(&value.b, pixels.data() + pixel * 16 + 8, sizeof(float));
        return glm::max(value, glm::vec3(0.f));
    }
    const uint8_t* source = pixels.data() + pixel * 4;
    if (texture.IsSrgb())
        return { SrgbToLinear(source[0]), SrgbToLinear(source[1]),
            SrgbToLinear(source[2]) };
    return glm::vec3(source[0], source[1], source[2]) / 255.f;
}

std::vector<uint8_t> MakeEnvironmentPreview(
    const Engine::Components::Texture& environment)
{
    std::vector<uint8_t> pixels(PreviewSize * PreviewSize * 4, 0);
    const glm::vec3 view(0.f, 0.f, 1.f);
    for (uint32_t y = 0; y < PreviewSize; ++y)
    for (uint32_t x = 0; x < PreviewSize; ++x)
    {
        const float nx = ((x + 0.5f) / PreviewSize) * 2.f - 1.f;
        const float ny = 1.f - ((y + 0.5f) / PreviewSize) * 2.f;
        const float radiusSquared = nx * nx + ny * ny;
        if (radiusSquared > 1.f)
            continue;
        const glm::vec3 normal(nx, ny, std::sqrt(1.f - radiusSquared));
        const glm::vec3 reflection = 2.f * glm::dot(normal, view) * normal - view;
        StorePixel(pixels, x, y, SampleEnvironment(environment, reflection));
    }
    return pixels;
}

std::vector<uint8_t> MakeImagePreview(
    const Engine::Components::Texture& image)
{
    const uint32_t width = image.GetWidth();
    const uint32_t height = image.GetHeight();
    const auto& source = image.GetPixels();
    if (!width || !height || source.size() <
        static_cast<size_t>(width) * height * 4 ||
        image.GetFormat() != Engine::Graphics::GraphicsTextureFormat::Rgba8)
        return {};

    std::vector<uint8_t> pixels(PreviewSize * PreviewSize * 4, 255);
    const float scale = std::min(static_cast<float>(PreviewSize) / width,
        static_cast<float>(PreviewSize) / height);
    const uint32_t drawWidth = std::max(1u, static_cast<uint32_t>(width * scale));
    const uint32_t drawHeight = std::max(1u, static_cast<uint32_t>(height * scale));
    const uint32_t left = (PreviewSize - drawWidth) / 2;
    const uint32_t top = (PreviewSize - drawHeight) / 2;
    for (uint32_t y = 0; y < PreviewSize; ++y)
    for (uint32_t x = 0; x < PreviewSize; ++x)
    {
        const size_t target = (static_cast<size_t>(y) * PreviewSize + x) * 4;
        const uint8_t background = ((x / 8 + y / 8) & 1) ? 78 : 95;
        pixels[target] = pixels[target + 1] = pixels[target + 2] = background;
        if (x < left || y < top || x >= left + drawWidth ||
            y >= top + drawHeight) continue;
        const uint32_t sourceX = std::min(width - 1,
            static_cast<uint32_t>((x - left) / scale));
        const uint32_t sourceY = std::min(height - 1,
            static_cast<uint32_t>((y - top) / scale));
        const size_t origin = (static_cast<size_t>(sourceY) * width + sourceX) * 4;
        const float alpha = source[origin + 3] / 255.f;
        for (size_t channel = 0; channel < 3; ++channel)
            pixels[target + channel] = static_cast<uint8_t>(
                source[origin + channel] * alpha + background * (1.f - alpha));
    }
    return pixels;
}

std::vector<uint8_t> MakeRigPreview(const Engine::Model::RigAsset& rig)
{
    if (rig.joints.empty()) return {};
    std::vector<uint8_t> pixels(PreviewSize * PreviewSize * 4, 255);
    for (size_t pixel = 0; pixel < pixels.size(); pixel += 4)
    {
        pixels[pixel] = 25;
        pixels[pixel + 1] = 34;
        pixels[pixel + 2] = 47;
    }
    const size_t count = rig.joints.size();
    std::vector<int> parents(count, -1);
    std::vector<int> depths(count, -1);
    int maximumDepth = 0;
    for (size_t joint = 0; joint < count; ++joint)
        for (size_t candidate = 0; candidate < count; ++candidate)
            if (joint != candidate &&
                rig.joints[joint].parentNodeIndex ==
                    static_cast<int>(rig.joints[candidate].nodeIndex))
            { parents[joint] = static_cast<int>(candidate); break; }
    const auto depthOf = [&](const auto& self, size_t joint, size_t remaining) -> int
    {
        if (!remaining || parents[joint] < 0) return 0;
        return 1 + self(self, static_cast<size_t>(parents[joint]), remaining - 1);
    };
    for (size_t joint = 0; joint < count; ++joint)
        maximumDepth = std::max(maximumDepth,
            depths[joint] = depthOf(depthOf, joint, count));
    const auto point = [&](size_t joint)
    {
        return std::pair<int, int>{
            12 + depths[joint] * 104 / std::max(1, maximumDepth),
            12 + static_cast<int>(joint * 104 / std::max<size_t>(1, count - 1)) };
    };
    const auto paint = [&](int x, int y, uint8_t radius,
        uint8_t red, uint8_t green, uint8_t blue)
    {
        for (int offsetY = -radius; offsetY <= radius; ++offsetY)
        for (int offsetX = -radius; offsetX <= radius; ++offsetX)
        {
            const int px = x + offsetX, py = y + offsetY;
            if (px < 0 || py < 0 || px >= static_cast<int>(PreviewSize) ||
                py >= static_cast<int>(PreviewSize)) continue;
            const size_t index = (static_cast<size_t>(py) * PreviewSize + px) * 4;
            pixels[index] = red;
            pixels[index + 1] = green;
            pixels[index + 2] = blue;
        }
    };
    for (size_t joint = 0; joint < count; ++joint)
    {
        if (parents[joint] < 0) continue;
        const auto [x0, y0] = point(joint);
        const auto [x1, y1] = point(static_cast<size_t>(parents[joint]));
        const int steps = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
        for (int step = 0; step <= steps; ++step)
            paint(x0 + (x1 - x0) * step / std::max(1, steps),
                y0 + (y1 - y0) * step / std::max(1, steps),
                0, 83, 154, 195);
    }
    for (size_t joint = 0; joint < count; ++joint)
    {
        const auto [x, y] = point(joint);
        paint(x, y, 2, 139, 222, 246);
    }
    return pixels;
}

std::vector<uint8_t> MakeMaterialPreview(const Engine::Components::Material& material)
{
    std::vector<uint8_t> pixels(PreviewSize * PreviewSize * 4, 0);
    const glm::vec3 view(0.f, 0.f, 1.f);
    const glm::vec3 key = glm::normalize(glm::vec3(-0.45f, 0.7f, 0.6f));
    const glm::vec3 rim = glm::normalize(glm::vec3(0.65f, 0.25f, 0.4f));
    const glm::vec3 base = glm::max(material.diffuseColor, glm::vec3(0.f));
    const float metallic = std::clamp(material.metallicFactor, 0.f, 1.f);
    const float roughness = std::clamp(material.roughnessFactor, 0.045f, 1.f);
    const glm::vec3 f0 = glm::mix(glm::vec3(0.04f), base, metallic);
    for (uint32_t y = 0; y < PreviewSize; ++y)
    for (uint32_t x = 0; x < PreviewSize; ++x)
    {
        const float nx = ((x + 0.5f) / PreviewSize) * 2.f - 1.f;
        const float ny = 1.f - ((y + 0.5f) / PreviewSize) * 2.f;
        const float radiusSquared = nx * nx + ny * ny;
        if (radiusSquared > 1.f)
            continue;
        const glm::vec3 normal(nx, ny, std::sqrt(1.f - radiusSquared));
        const float keyLight = std::max(glm::dot(normal, key), 0.f);
        const float rimLight = std::max(glm::dot(normal, rim), 0.f);
        const glm::vec3 halfVector = glm::normalize(key + view);
        const float specularPower = glm::mix(192.f, 3.f, roughness);
        const float specular = std::pow(std::max(glm::dot(normal, halfVector), 0.f),
            specularPower) * glm::mix(1.25f, 0.18f, roughness);
        const glm::vec3 reflection = 2.f * glm::dot(normal, view) * normal - view;
        const float skyBlend = std::clamp(reflection.y * 0.5f + 0.5f, 0.f, 1.f);
        const glm::vec3 studioEnvironment = glm::mix(
            glm::vec3(0.035f, 0.045f, 0.07f),
            glm::vec3(0.8f, 0.9f, 1.15f), skyBlend);
        const glm::vec3 diffuse = base * (1.f - metallic) *
            (0.08f + keyLight * 0.9f + rimLight * 0.18f);
        const glm::vec3 reflected = studioEnvironment * f0 *
            glm::mix(1.f, 0.25f, roughness) * material.reflectionStrength;
        StorePixel(pixels, x, y,
            diffuse + reflected + f0 * specular + material.emissiveColor);
    }
    return pixels;
}

glm::vec3 PreviewRotation(glm::vec3 value)
{
    constexpr float yaw = -0.65f;
    constexpr float pitch = 0.45f;
    const glm::mat3 yawRotation(
        std::cos(yaw), 0.f, -std::sin(yaw),
        0.f, 1.f, 0.f,
        std::sin(yaw), 0.f, std::cos(yaw));
    const glm::mat3 pitchRotation(
        1.f, 0.f, 0.f,
        0.f, std::cos(pitch), std::sin(pitch),
        0.f, -std::sin(pitch), std::cos(pitch));
    return pitchRotation * yawRotation * value;
}

std::vector<Engine::Model::AnimationVertex> LoadModelVertices(const std::string& path)
{
    Assimp::Importer importer;
    const aiScene* scene = importer.ReadFile(path,
        aiProcess_Triangulate | aiProcess_PreTransformVertices |
        aiProcess_JoinIdenticalVertices | aiProcess_GenSmoothNormals);
    if (!scene)
        return {};

    std::vector<Engine::Model::AnimationVertex> vertices;
    constexpr size_t triangleLimit = 100000;
    vertices.reserve(std::min<size_t>(triangleLimit * 3, 65536));
    for (unsigned meshIndex = 0; meshIndex < scene->mNumMeshes &&
        vertices.size() < triangleLimit * 3; ++meshIndex)
    {
        const aiMesh* mesh = scene->mMeshes[meshIndex];
        for (unsigned faceIndex = 0; faceIndex < mesh->mNumFaces &&
            vertices.size() < triangleLimit * 3; ++faceIndex)
        {
            const aiFace& face = mesh->mFaces[faceIndex];
            if (face.mNumIndices != 3)
                continue;
            for (unsigned corner = 0; corner < 3; ++corner)
            {
                const unsigned index = face.mIndices[corner];
                Engine::Model::AnimationVertex vertex{};
                const aiVector3D& position = mesh->mVertices[index];
                vertex.pos[0] = position.x;
                vertex.pos[1] = position.y;
                vertex.pos[2] = position.z;
                if (mesh->HasNormals())
                {
                    const aiVector3D& normal = mesh->mNormals[index];
                    vertex.normal[0] = normal.x;
                    vertex.normal[1] = normal.y;
                    vertex.normal[2] = normal.z;
                }
                vertices.push_back(vertex);
            }
        }
    }
    return vertices;
}

std::string FirstPrefabMesh(const std::string& prefabPath)
{
    std::ifstream input(prefabPath);
    if (!input)
        return {};
    const std::string contents((std::istreambuf_iterator<char>(input)), {});
    static const std::regex meshPattern(
        R"((?:Mesh\.file\s*=\s*"|<Mesh\.file>\s*|"file"\s*:\s*")([^"<]+\.(?:mesh|obj|fbx|gltf|glb)))",
        std::regex::icase);
    std::smatch match;
    if (!std::regex_search(contents, match, meshPattern) || match.size() < 2)
        return {};
    std::string result = match[1].str();
    for (size_t position = 0;
        (position = result.find("\\\\", position)) != std::string::npos;)
        result.replace(position, 2, "\\");
    std::filesystem::path reference(result);
    const std::filesystem::path resolved =
        Engine::Components::Mesh::ResolveFilePath(result);
    if (std::filesystem::exists(resolved))
        return resolved.string();

    const std::filesystem::path prefab(prefabPath);
    const std::filesystem::path adjacent = prefab.parent_path() / reference;
    if (std::filesystem::exists(adjacent))
        return adjacent.string();

    // Serialized asset references are rooted at the project's Assets folder.
    // Find that ancestor so both project assets and Engine/Core/Assets resolve.
    for (std::filesystem::path ancestor = prefab.parent_path();
        !ancestor.empty(); ancestor = ancestor.parent_path())
    {
        std::string name = ancestor.filename().string();
        std::transform(name.begin(), name.end(), name.begin(),
            [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
        if (name == "assets")
        {
            const std::filesystem::path projectRelative =
                ancestor.parent_path() / reference;
            if (std::filesystem::exists(projectRelative))
                return projectRelative.string();
            break;
        }
        if (ancestor == ancestor.root_path())
            break;
    }
    return {};
}

std::vector<uint8_t> MakeMeshPreview(
    const std::vector<Engine::Model::AnimationVertex>& vertices)
{
    if (vertices.size() < 3)
        return {};
    glm::vec3 minimum(std::numeric_limits<float>::max());
    glm::vec3 maximum(std::numeric_limits<float>::lowest());
    for (const auto& vertex : vertices)
    {
        const glm::vec3 position(vertex.pos[0], vertex.pos[1], vertex.pos[2]);
        minimum = glm::min(minimum, position);
        maximum = glm::max(maximum, position);
    }
    const glm::vec3 center = (minimum + maximum) * 0.5f;
    const float extent = std::max({ maximum.x - minimum.x,
        maximum.y - minimum.y, maximum.z - minimum.z, 0.0001f });
    std::vector<uint8_t> pixels(PreviewSize * PreviewSize * 4, 0);
    std::vector<float> depth(PreviewSize * PreviewSize,
        std::numeric_limits<float>::max());
    const glm::vec3 light = glm::normalize(glm::vec3(-0.35f, 0.8f, 0.55f));

    struct Projected { float x, y, z; glm::vec3 position; };
    const auto project = [&](const Engine::Model::AnimationVertex& vertex)
    {
        const glm::vec3 rotated = PreviewRotation(
            (glm::vec3(vertex.pos[0], vertex.pos[1], vertex.pos[2]) - center) /
            extent);
        return Projected{
            (rotated.x * 0.82f + 0.5f) * PreviewSize,
            (0.5f - rotated.y * 0.82f) * PreviewSize,
            rotated.z, rotated };
    };
    for (size_t triangle = 0; triangle + 2 < vertices.size(); triangle += 3)
    {
        const Projected a = project(vertices[triangle]);
        const Projected b = project(vertices[triangle + 1]);
        const Projected c = project(vertices[triangle + 2]);
        const float area = (b.x - a.x) * (c.y - a.y) -
            (b.y - a.y) * (c.x - a.x);
        if (std::abs(area) < 0.0001f)
            continue;
        const int x0 = std::clamp(static_cast<int>(std::floor(
            std::min({ a.x, b.x, c.x }))), 0, static_cast<int>(PreviewSize) - 1);
        const int x1 = std::clamp(static_cast<int>(std::ceil(
            std::max({ a.x, b.x, c.x }))), 0, static_cast<int>(PreviewSize) - 1);
        const int y0 = std::clamp(static_cast<int>(std::floor(
            std::min({ a.y, b.y, c.y }))), 0, static_cast<int>(PreviewSize) - 1);
        const int y1 = std::clamp(static_cast<int>(std::ceil(
            std::max({ a.y, b.y, c.y }))), 0, static_cast<int>(PreviewSize) - 1);
        glm::vec3 normal = glm::cross(b.position - a.position,
            c.position - a.position);
        if (glm::dot(normal, normal) < 0.000001f)
            continue;
        normal = glm::normalize(normal);
        const float lighting = 0.22f + 0.78f * std::abs(glm::dot(normal, light));
        const glm::vec3 color = glm::mix(glm::vec3(0.18f, 0.35f, 0.58f),
            glm::vec3(0.65f, 0.82f, 1.f), lighting) * lighting;
        for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
        {
            const float px = x + 0.5f;
            const float py = y + 0.5f;
            const float first = ((b.x - px) * (c.y - py) -
                (b.y - py) * (c.x - px)) / area;
            const float second = ((c.x - px) * (a.y - py) -
                (c.y - py) * (a.x - px)) / area;
            const float third = 1.f - first - second;
            if (first < 0.f || second < 0.f || third < 0.f)
                continue;
            const float z = first * a.z + second * b.z + third * c.z;
            const size_t index = static_cast<size_t>(y) * PreviewSize + x;
            if (z >= depth[index])
                continue;
            depth[index] = z;
            StorePixel(pixels, static_cast<uint32_t>(x),
                static_cast<uint32_t>(y), color);
        }
    }
    return pixels;
}

std::vector<uint8_t> MakeScenePreview(Engine::Scene::Scene& scene)
{
    Engine::Components::Camera* camera = scene.FindGameCamera();
    if (!camera)
        return {};

    std::vector<uint8_t> pixels(PreviewSize * PreviewSize * 4, 255);
    for (uint32_t y = 0; y < PreviewSize; ++y)
    for (uint32_t x = 0; x < PreviewSize; ++x)
    {
        const float blend = static_cast<float>(y) / PreviewSize;
        const size_t index = (static_cast<size_t>(y) * PreviewSize + x) * 4;
        pixels[index] = static_cast<uint8_t>(25.f + blend * 12.f);
        pixels[index + 1] = static_cast<uint8_t>(31.f + blend * 14.f);
        pixels[index + 2] = static_cast<uint8_t>(43.f + blend * 17.f);
    }
    std::vector<float> depth(PreviewSize * PreviewSize,
        std::numeric_limits<float>::max());
    const glm::mat4 viewProjection = camera->GetProjectionMatrix(1.f) *
        camera->GetViewMatrix();
    const glm::vec3 light = glm::normalize(glm::vec3(-0.4f, 0.75f, -0.5f));
    size_t triangleCount = 0;
    constexpr size_t triangleLimit = 150000;

    struct Projected { float x, y, z; glm::vec3 world; };
    for (const auto& objectOwner : scene.GetObjects())
    {
        Engine::Core::Object* object = objectOwner.get();
        if (!object || !object->IsEnabledInHierarchy())
            continue;
        const auto* mesh = object->GetComponent<Engine::Components::Mesh>();
        if (!mesh || mesh->GetVertices().size() < 3)
            continue;
        const auto* material =
            object->GetComponent<Engine::Components::Material>();
        const glm::vec3 baseColor = material
            ? glm::max(material->diffuseColor, glm::vec3(0.f))
            : glm::vec3(0.45f, 0.65f, 0.9f);
        const glm::mat4 world = object->transform.GetWorldMatrix();
        const auto project = [&](const Engine::Model::AnimationVertex& vertex,
            Projected& result)
        {
            const glm::vec4 worldPosition = world * glm::vec4(
                vertex.pos[0], vertex.pos[1], vertex.pos[2], 1.f);
            const glm::vec4 clip = viewProjection * worldPosition;
            if (clip.w <= 0.0001f)
                return false;
            const glm::vec3 ndc = glm::vec3(clip) / clip.w;
            result = {
                (ndc.x * 0.5f + 0.5f) * PreviewSize,
                (0.5f - ndc.y * 0.5f) * PreviewSize,
                ndc.z, glm::vec3(worldPosition) };
            return true;
        };

        const auto& vertices = mesh->GetVertices();
        for (size_t triangle = 0; triangle + 2 < vertices.size() &&
            triangleCount < triangleLimit; triangle += 3, ++triangleCount)
        {
            Projected a{}, b{}, c{};
            if (!project(vertices[triangle], a) ||
                !project(vertices[triangle + 1], b) ||
                !project(vertices[triangle + 2], c))
                continue;
            if ((a.z < 0.f && b.z < 0.f && c.z < 0.f) ||
                (a.z > 1.f && b.z > 1.f && c.z > 1.f))
                continue;
            const float area = (b.x - a.x) * (c.y - a.y) -
                (b.y - a.y) * (c.x - a.x);
            if (std::abs(area) < 0.0001f)
                continue;
            const int x0 = std::clamp(static_cast<int>(std::floor(
                std::min({ a.x, b.x, c.x }))), 0,
                static_cast<int>(PreviewSize) - 1);
            const int x1 = std::clamp(static_cast<int>(std::ceil(
                std::max({ a.x, b.x, c.x }))), 0,
                static_cast<int>(PreviewSize) - 1);
            const int y0 = std::clamp(static_cast<int>(std::floor(
                std::min({ a.y, b.y, c.y }))), 0,
                static_cast<int>(PreviewSize) - 1);
            const int y1 = std::clamp(static_cast<int>(std::ceil(
                std::max({ a.y, b.y, c.y }))), 0,
                static_cast<int>(PreviewSize) - 1);
            glm::vec3 normal = glm::cross(b.world - a.world, c.world - a.world);
            if (glm::dot(normal, normal) < 0.000001f)
                continue;
            normal = glm::normalize(normal);
            const float lighting = 0.25f + 0.75f *
                std::abs(glm::dot(normal, light));
            const glm::vec3 color = baseColor * lighting;
            for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
            {
                const float px = x + 0.5f;
                const float py = y + 0.5f;
                const float first = ((b.x - px) * (c.y - py) -
                    (b.y - py) * (c.x - px)) / area;
                const float second = ((c.x - px) * (a.y - py) -
                    (c.y - py) * (a.x - px)) / area;
                const float third = 1.f - first - second;
                if (first < 0.f || second < 0.f || third < 0.f)
                    continue;
                const float z = first * a.z + second * b.z + third * c.z;
                const size_t index = static_cast<size_t>(y) * PreviewSize + x;
                if (z < 0.f || z > 1.f || z >= depth[index])
                    continue;
                depth[index] = z;
                StorePixel(pixels, static_cast<uint32_t>(x),
                    static_cast<uint32_t>(y), color);
            }
        }
        if (triangleCount >= triangleLimit)
            break;
    }
    return pixels;
}

bool WriteScenePreview(const std::string& path,
    const std::vector<uint8_t>& pixels)
{
    if (pixels.size() != PreviewSize * PreviewSize * 4)
        return false;
    std::ofstream output(ScenePreviewPath(path), std::ios::binary | std::ios::trunc);
    if (!output)
        return false;
    const uint32_t dimensions[3] = { ScenePreviewMagic, PreviewSize, PreviewSize };
    output.write(reinterpret_cast<const char*>(dimensions), sizeof(dimensions));
    output.write(reinterpret_cast<const char*>(pixels.data()),
        static_cast<std::streamsize>(pixels.size()));
    return output.good();
}

std::vector<uint8_t> ReadScenePreview(const std::string& path)
{
    std::ifstream input(ScenePreviewPath(path), std::ios::binary);
    uint32_t dimensions[3]{};
    input.read(reinterpret_cast<char*>(dimensions), sizeof(dimensions));
    if (!input || dimensions[0] != ScenePreviewMagic ||
        dimensions[1] != PreviewSize || dimensions[2] != PreviewSize)
        return {};
    std::vector<uint8_t> pixels(PreviewSize * PreviewSize * 4);
    input.read(reinterpret_cast<char*>(pixels.data()),
        static_cast<std::streamsize>(pixels.size()));
    return input ? pixels : std::vector<uint8_t>{};
}

std::shared_ptr<Engine::Graphics::IGraphicsTexture> Upload(
    Engine::Graphics::IGraphicsProvider* provider, const std::vector<uint8_t>& pixels)
{
    if (!provider || !provider->GetTextureFactory())
        return nullptr;
    return provider->GetTextureFactory()->CreateTexture2D(
        PreviewSize, PreviewSize, pixels.data(), 1,
        Engine::Graphics::GraphicsTextureFormat::Rgba8, true);
}
}

bool AssetPreviewCache::Supports(const std::string& path)
{
    const std::string extension = Extension(path);
    static constexpr std::array<const char*, 25> supported{
        ".material", ".mat", ".hdr", ".exr", ".png", ".jpg", ".jpeg",
        ".bmp", ".dds", ".tga", ".ktx2", ".gif", ".tif", ".tiff",
        ".obj", ".fbx", ".mesh", ".gltf", ".glb", ".ply", ".stl",
        ".prefab", ".scene", ".brush", ".rig" };
    return std::find(supported.begin(), supported.end(), extension) != supported.end();
}

bool AssetPreviewCache::IsCircularPreview(const std::string& path)
{
    const std::string extension = Extension(path);
    return extension == ".material" || extension == ".mat" ||
        extension == ".hdr" || extension == ".exr";
}

namespace
{
std::vector<uint8_t> PreparePreview(const std::string& path)
{
    const std::string extension = Extension(path);
    if (extension == ".material" || extension == ".mat")
    {
        // This preview samples scalar colors only. Avoid live Texture::Acquire
        // and generic cache pruning from a worker when reading material assets.
        Engine::Components::Material material;
        const auto root=Engine::Serialization::JsonParseFile(path);
        const auto color=[&](const char* key,glm::vec3 fallback) {
            const auto& value=root[key];
            return value.IsArray() && value.ArraySize()>=3 ? glm::vec3(
                value.ArrayAt(0).AsFloat(),value.ArrayAt(1).AsFloat(),value.ArrayAt(2).AsFloat()):fallback;
        };
        material.diffuseColor=color("baseColor",material.diffuseColor);
        material.emissiveColor=color("emissive",material.emissiveColor);
        if(root.Has("metallic")) material.metallicFactor=root["metallic"].AsFloat();
        if(root.Has("roughness")) material.roughnessFactor=root["roughness"].AsFloat();
        if(root.Has("reflectionStrength")) material.reflectionStrength=root["reflectionStrength"].AsFloat();
        material.Validate();
        return MakeMaterialPreview(material);
    }
    else if (extension == ".rig")
    {
        const auto rig = Engine::Model::RigAsset::Load(path);
        if (rig) return MakeRigPreview(*rig);
    }
    else if (extension == ".brush")
    {
        Paint::BrushPreset brush;
        std::string brushError;
        if (Paint::LoadBrushPreset(path, brush, brushError))
            return MakeBrushPreview(brush);
    }
    else if (extension == ".scene")
    {
        const std::vector<uint8_t> pixels = ReadScenePreview(path);
        if (!pixels.empty())
            return pixels;
    }
    else
    {
        const bool highDynamicRange =
            extension == ".hdr" || extension == ".exr";
        const bool model = extension == ".obj" || extension == ".fbx" ||
            extension == ".mesh" || extension == ".gltf" ||
            extension == ".glb" || extension == ".ply" ||
            extension == ".stl" || extension == ".prefab";
        if (model)
        {
            std::string meshPath = extension == ".prefab"
                ? FirstPrefabMesh(path) : path;
            std::vector<Engine::Model::AnimationVertex> vertices;
            const std::string meshExtension = Extension(meshPath);
            if (meshExtension == ".mesh" || meshExtension == ".obj")
            {
                try
                {
                    Engine::Components::Mesh mesh;
                    mesh.LoadFromFile(meshPath);
                    vertices = mesh.GetVertices();
                }
                catch (...) {}
            }
            else if (!meshPath.empty())
                vertices = LoadModelVertices(meshPath);
            const std::vector<uint8_t> pixels = MakeMeshPreview(vertices);
            if (!pixels.empty())
                return pixels;
        }
        else
        {
            auto image=Engine::Components::Texture::DecodeDetached(path,!highDynamicRange);
            if(image) return highDynamicRange ? MakeEnvironmentPreview(*image):MakeImagePreview(*image);
        }
    }
    return {};
}
std::filesystem::file_time_type PreviewStamp(const std::string& path)
{
    std::error_code error;
    // A scene thumbnail is a derived sidecar and may change without a scene save.
    const auto source=Extension(path)==".scene" ? ScenePreviewPath(path):std::filesystem::path(path);
    const auto stamp=std::filesystem::last_write_time(source,error);
    return error ? std::filesystem::file_time_type::min():stamp;
}
}

bool AssetPreviewCache::Poll()
{
    bool changed=false;
    const auto now=Clock::now();
    for(auto it=m_requests.begin();it!=m_requests.end();)
    {
        auto entry=it->second;
        if(now-entry->lastUse>std::chrono::seconds(30) && !entry->pending.valid()) { it=m_requests.erase(it); continue; }
        if(!entry->notified && (entry->invalidated || (entry->pending.valid() &&
            entry->pending.wait_for(std::chrono::seconds(0))==std::future_status::ready) ||
            (!entry->pending.valid() && now-entry->lastUse<=std::chrono::seconds(2) && now>=entry->checkAfter)))
        { entry->notified=true; changed=true; }
        ++it;
    }
    if(m_waitingForSlot && PreviewJobs->load()<2) { m_waitingForSlot=false; changed=true; }
    return changed;
}

void* AssetPreviewCache::Get(const std::string& path,
    Engine::Graphics::IGraphicsProvider* graphicsProvider)
{
    if(!graphicsProvider || !Supports(path)) return nullptr;
    const auto key=Engine::Memory::CacheStore::PathKey(path);
    auto entry=s_entries[key].lock();
    if(!entry || entry->provider!=graphicsProvider)
    {
        entry=std::make_shared<Entry>(); entry->provider=graphicsProvider; s_entries[key]=entry;
        if(--s_creationsUntilPrune==0)
        {
            s_creationsUntilPrune=128;
            for(auto it=s_entries.begin();it!=s_entries.end();)
                if(it->second.expired()) it=s_entries.erase(it); else ++it;
        }
    }
    if(entry->invalidated)
    {
        entry->cancelled->store(true);
        entry->pending={}; entry->initialized=false; entry->invalidated=false;
        entry->checkAfter={}; entry->notified=false;
    }
    const auto now=Clock::now(); entry->lastUse=now; m_requests[key]=entry;
    if(entry->pending.valid() && entry->pending.wait_for(std::chrono::seconds(0))==std::future_status::ready)
    {
        try
        {
            auto prepared=entry->pending.get();
            if(prepared.stable)
            {
                if(prepared.changed)
                    entry->generated=prepared.pixels.empty() ? nullptr:Upload(graphicsProvider,prepared.pixels);
                entry->writeTime=prepared.writeTime; entry->initialized=true;
            }
        }
        catch(...) { /* Keep the last good thumbnail after an IO/decoder failure. */ }
        entry->checkAfter=now+std::chrono::seconds(1); entry->notified=false;
    }
    if(!entry->pending.valid() && now>=entry->checkAfter)
    {
        if(PreviewJobs->load()<2)
        {
            const auto stamp=entry->writeTime; const bool initialized=entry->initialized;
            auto jobs=PreviewJobs; ++*jobs; entry->notified=false;
            auto cancelled=std::make_shared<std::atomic<bool>>(false); entry->cancelled=cancelled;
            try { entry->pending=Engine::Threading::JobScheduler::Get().Submit([path,stamp,initialized,jobs,cancelled] {
                struct Finish { std::shared_ptr<std::atomic<unsigned>> jobs; ~Finish() { --*jobs; } } finish{jobs};
                Prepared prepared;
                if(cancelled->load()) { prepared.stable=false; return prepared; }
                prepared.writeTime=PreviewStamp(path);
                prepared.changed=!initialized || prepared.writeTime!=stamp;
                if(prepared.changed && prepared.writeTime!=std::filesystem::file_time_type::min() && !cancelled->load()) prepared.pixels=PreparePreview(path);
                prepared.stable=!cancelled->load() && PreviewStamp(path)==prepared.writeTime;
                return prepared;
            }); } catch(...) { --*jobs; entry->checkAfter=now+std::chrono::seconds(1); }
        }
        else m_waitingForSlot=true;
    }
    return entry->generated ? entry->generated->GetUiHandle():nullptr;
}

bool AssetPreviewCache::CaptureScene(const std::string& path,
    Engine::Scene::Scene& scene,
    Engine::Graphics::IGraphicsProvider* graphicsProvider)
{
    const std::vector<uint8_t> pixels = MakeScenePreview(scene);
    if (pixels.empty())
    {
        RemovePersistentPreview(path);
        return false;
    }
    if (!WriteScenePreview(path, pixels))
        return false;
    InvalidateEntries(path);
    (void)graphicsProvider; // Publication is deferred until the next browser draw.
    return true;
}

void AssetPreviewCache::MovePersistentPreview(const std::string& oldPath,
    const std::string& newPath)
{
    if (Extension(oldPath) != ".scene" || Extension(newPath) != ".scene")
        return;
    std::error_code error;
    const std::filesystem::path oldPreview = ScenePreviewPath(oldPath);
    const std::filesystem::path newPreview = ScenePreviewPath(newPath);
    if (std::filesystem::exists(oldPreview, error))
    {
        std::filesystem::rename(oldPreview, newPreview, error);
        if (error)
        {
            error.clear();
            std::filesystem::copy_file(oldPreview, newPreview,
                std::filesystem::copy_options::overwrite_existing, error);
            if (!error)
                std::filesystem::remove(oldPreview, error);
        }
    }
    InvalidateEntries(oldPath);
    InvalidateEntries(newPath);
}

void AssetPreviewCache::RemovePersistentPreview(const std::string& path)
{
    if (Extension(path) != ".scene")
        return;
    std::error_code error;
    std::filesystem::remove(ScenePreviewPath(path), error);
    InvalidateEntries(path);
}

void AssetPreviewCache::InvalidateEntries(const std::string& path)
{
    const auto found=s_entries.find(Engine::Memory::CacheStore::PathKey(path));
    if(found!=s_entries.end()) if(auto entry=found->second.lock())
    { entry->cancelled->store(true); entry->invalidated=true; entry->notified=false; }
}

void AssetPreviewCache::Invalidate(const std::string& path)
{
    InvalidateEntries(path);
}

void AssetPreviewCache::Clear()
{
    m_requests.clear(); m_waitingForSlot=false;
    for(auto& pair:s_entries) if(auto entry=pair.second.lock()) { entry->cancelled->store(true); entry->invalidated=true; entry->notified=false; }
}
}
