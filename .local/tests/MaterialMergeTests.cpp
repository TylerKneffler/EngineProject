// Merge materials (Engine/Editor/Core/Mesh/MaterialMerge, through ObjectCombine):
// untextured colours fold into vertex colours; textured materials share atlases
// whose texels at the new uvs equal what the old materials drew at the old uvs
// (tint, factors and a tiling texture included); a material with a custom
// shader keeps its own. Writes Assets/Buildings/CityKitTest/MergeTest (ignored).
#include "Engine/Editor/Core/Mesh/ObjectCombine.h"
#include "Engine/Editor/Core/Paint/PngPaintWriter.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <memory>

using Engine::Components::Material;
using Engine::Components::Mesh;
using Engine::Components::Texture;
using Engine::Core::Object;
using Engine::Editor::CombineObjects;
using Engine::Editor::ObjectCombineSettings;
using Vertex = Mesh::Vertex;

namespace
{
int g_failures = 0, g_checks = 0;
void RequireAt(bool condition, const char* text, int line)
{
    ++g_checks;
    if (condition) return;
    std::cerr << "MaterialMerge failed at line " << line << ": " << text << '\n';
    ++g_failures;
}
#define Require(condition) RequireAt((condition), #condition, __LINE__)

const std::filesystem::path Assets = "Engine/Core/Assets";
const std::filesystem::path Folder = Assets / "Buildings/CityKitTest/MergeTest";
const std::string Portable = "Assets/Buildings/CityKitTest/MergeTest/";

// A unit quad facing +z at x, with uvs scaled by `tiling`.
Object* Quad(Engine::Scene::Scene& scene, const std::string& name, float x, float tiling)
{
    Object* object = scene.AddObject(name);
    object->transform.position = {x, 0.f, 0.f};
    std::vector<Vertex> vertices(4);
    const float corners[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    for (int i = 0; i < 4; ++i)
    {
        vertices[i].pos[0] = corners[i][0]; vertices[i].pos[1] = corners[i][1];
        vertices[i].normal[2] = 1.f;
        vertices[i].uv[0] = corners[i][0] * tiling; vertices[i].uv[1] = corners[i][1] * tiling;
        vertices[i].tangent[0] = 1.f; vertices[i].tangent[3] = 1.f;
        for (int c = 0; c < 4; ++c) vertices[i].color[c] = 1.f;
    }
    object->AddComponent<Mesh>()->SetIndexedGeometry(std::move(vertices), {0, 1, 2, 0, 2, 3});
    return object;
}

// A test texture: an 8x8 pattern of `a` and `b` quadrants.
std::string Pattern(const std::string& file, glm::u8vec4 a, glm::u8vec4 b)
{
    std::vector<uint8_t> rgba(8 * 8 * 4);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x)
        {
            const glm::u8vec4 c = ((x < 4) != (y < 4)) ? a : b;
            for (int k = 0; k < 4; ++k) rgba[(y * 8 + x) * 4 + k] = c[k];
        }
    std::string error;
    std::filesystem::create_directories(Folder);
    Engine::Editor::Paint::SavePng(Folder / file, 8, 8, rgba, error);
    Texture::Invalidate((Folder / file).string());
    return Portable + file;
}

struct Pixels
{
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
    explicit Pixels(const std::string& path)
    {
        if (auto texture = Texture::DecodeDetached(Mesh::ResolveFilePath(path), true))
        { rgba = texture->GetPixels(); width = static_cast<int>(texture->GetWidth()); height = static_cast<int>(texture->GetHeight()); }
    }
    // Nearest texel at uv (repeating).
    glm::vec4 At(float u, float v) const
    {
        int x = static_cast<int>(std::floor(u * width)), y = static_cast<int>(std::floor(v * height));
        x = ((x % width) + width) % width; y = ((y % height) + height) % height;
        const uint8_t* p = &rgba[(static_cast<size_t>(y) * width + x) * 4];
        return glm::vec4(p[0], p[1], p[2], p[3]) / 255.f;
    }
};

std::vector<Object*> MeshObjects(Object* root)
{
    std::vector<Object*> out;
    if (root->GetComponent<Mesh>()) out.push_back(root);
    for (auto* child : root->Children) for (auto* found : MeshObjects(child)) out.push_back(found);
    return out;
}
}

int main()
{
    Engine::Serialization::SceneSerializer::EnsureBuiltinsRegistered();
    std::error_code error;
    std::filesystem::remove_all(Folder, error);

    // Untextured: three colours fold into the vertices.
    {
        Engine::Scene::Scene scene;
        std::vector<Object*> parts;
        const glm::vec3 colours[3] = {{1.f, 0.f, 0.f}, {0.f, .5f, 0.f}, {.2f, .3f, .9f}};
        for (int i = 0; i < 3; ++i)
        {
            Object* quad = Quad(scene, "Quad " + std::to_string(i), 2.f * i, 1.f);
            auto* material = quad->AddComponent<Material>();
            material->diffuseColor = colours[i];
            material->useVertexColors = i != 2;   // the third drew no vertex colours
            parts.push_back(quad);
        }
        ObjectCombineSettings settings;
        settings.name = "Colours";
        settings.mergeMaterials = true;
        std::string report;
        Object* result = CombineObjects(scene, parts, settings, Folder, Assets, report);
        std::printf("%s\n", report.c_str());
        Require(result != nullptr);
        if (result)
        {
            const auto meshes = MeshObjects(result);
            Require(meshes.size() == 1);
            auto* material = result->GetComponent<Material>();
            Require(material && material->diffuseColor == glm::vec3(1.f) && material->useVertexColors);
            // Each quad's vertices carry its colour (the quads sit 2 m apart along x).
            bool coloured = true;
            for (const auto& v : result->GetComponent<Mesh>()->GetVertices())
            {
                const int quad = static_cast<int>(std::floor((v.pos[0] + 2.5f + .01f) / 2.f));   // pivot at the bounds' centre
                if (quad < 0 || quad > 2) { coloured = false; continue; }
                for (int c = 0; c < 3; ++c) coloured &= std::abs(v.color[c] - colours[quad][c]) < 1.e-5f;
            }
            Require(coloured);
        }
    }

    // Textured: an atlas; texels at the new uvs match the old materials.
    {
        Engine::Scene::Scene scene;
        const std::string red = Pattern("red.png", {255, 0, 0, 255}, {255, 255, 255, 255});
        const std::string blue = Pattern("blue.png", {0, 0, 255, 255}, {0, 0, 0, 255});
        struct Spec { std::string texture; glm::vec3 diffuse, tint; float tiling, metallic, roughness; };
        const Spec specs[3] = {
            {red, {1.f, 1.f, 1.f}, {1.f, 1.f, 1.f}, 1.f, 0.f, .8f},
            {blue, {1.f, .5f, 1.f}, {.5f, 1.f, 1.f}, 2.f, 1.f, .3f},   // tinted, tiled twice
            {"", {.25f, .75f, .5f}, {1.f, 1.f, 1.f}, 1.f, .5f, .5f}};   // untextured
        std::vector<Object*> parts;
        std::vector<std::unique_ptr<Pixels>> sources;
        for (int i = 0; i < 3; ++i)
        {
            Object* quad = Quad(scene, "Textured " + std::to_string(i), 2.f * i, specs[i].tiling);
            auto* material = quad->AddComponent<Material>();
            material->diffuseColor = specs[i].diffuse;
            material->baseColorTextureTint = specs[i].tint;
            material->metallicFactor = specs[i].metallic;
            material->roughnessFactor = specs[i].roughness;
            if (!specs[i].texture.empty()) material->SetBaseColorTexture(specs[i].texture);
            sources.push_back(specs[i].texture.empty() ? nullptr : std::make_unique<Pixels>(specs[i].texture));
            parts.push_back(quad);
        }
        // What each quad drew at a point (u, v in 0..1 across it).
        const auto before = [&](int quad, float u, float v) {
            glm::vec3 colour = specs[quad].diffuse;
            if (sources[quad])
                colour *= glm::vec3(sources[quad]->At(u * specs[quad].tiling, v * specs[quad].tiling)) * specs[quad].tint;
            return colour;
        };
        ObjectCombineSettings settings;
        settings.name = "Textured";
        settings.mergeMaterials = true;
        settings.geometry.weldVertices = false;
        std::string report;
        Object* result = CombineObjects(scene, parts, settings, Folder, Assets, report);
        std::printf("%s\n", report.c_str());
        Require(result != nullptr);
        if (result)
        {
            Require(MeshObjects(result).size() == 1);
            auto* material = result->GetComponent<Material>();
            Require(material && material->baseColorTexture && material->metallicRoughnessTexture);
            Require(material && material->diffuseColor == glm::vec3(1.f) && material->metallicFactor == 1.f);
            if (material && material->baseColorTexture && material->metallicRoughnessTexture)
            {
                const Pixels atlas(material->baseColorTexture->GetFilePath());
                const Pixels metalRough(material->metallicRoughnessTexture->GetFilePath());
                Require(atlas.width > 0 && atlas.height > 0);
                // Each quad's triangle (0, 1, 2): sample its interior by barycentric weights.
                const auto& vertices = result->GetComponent<Mesh>()->GetVertices();
                const auto& indices = result->GetComponent<Mesh>()->GetIndices();
                float worst = 0.f, worstMetal = 0.f;
                for (size_t t = 0; t + 2 < indices.size(); t += 3)
                {
                    const Vertex& a = vertices[indices[t]];
                    const Vertex& b = vertices[indices[t + 1]];
                    const Vertex& c = vertices[indices[t + 2]];
                    // The result's origin is the bounds' bottom centre (x 2.5): quad i spans x 2i-2.5 .. 2i-1.5.
                    const int quad = static_cast<int>(std::floor(((a.pos[0] + b.pos[0] + c.pos[0]) / 3.f + 2.5f) / 2.f));
                    for (const glm::vec3 w : {glm::vec3(.6f, .2f, .2f), glm::vec3(.2f, .6f, .2f), glm::vec3(.2f, .2f, .6f)})
                    {
                        const glm::vec2 local = w.x * glm::vec2(a.pos[0], a.pos[1]) + w.y * glm::vec2(b.pos[0], b.pos[1]) +
                            w.z * glm::vec2(c.pos[0], c.pos[1]);
                        const float u = local.x + 2.5f - 2.f * quad, v = local.y;
                        const glm::vec2 uv = w.x * glm::vec2(a.uv[0], a.uv[1]) + w.y * glm::vec2(b.uv[0], b.uv[1]) + w.z * glm::vec2(c.uv[0], c.uv[1]);
                        const glm::vec3 now = glm::vec3(atlas.At(uv.x, uv.y));
                        const glm::vec3 was = before(quad, u, v);
                        worst = std::max(worst, glm::length(now - was));
                        const glm::vec4 mr = metalRough.At(uv.x, uv.y);
                        worstMetal = std::max({worstMetal, std::abs(mr.b - specs[quad].metallic), std::abs(mr.g - specs[quad].roughness)});
                    }
                }
                std::printf("atlas %dx%d: worst colour error %.3f, metal/roughness %.3f\n", atlas.width, atlas.height, worst, worstMetal);
                Require(worst < .05f);
                Require(worstMetal < .02f);
            }
        }
    }

    // A custom shader keeps its own material.
    {
        Engine::Scene::Scene scene;
        Object* plain = Quad(scene, "Plain", 0.f, 1.f);
        plain->AddComponent<Material>()->diffuseColor = {1.f, 0.f, 0.f};
        Object* special = Quad(scene, "Special", 2.f, 1.f);
        auto* material = special->AddComponent<Material>();
        material->diffuseColor = {0.f, 1.f, 0.f};
        material->shader = "Assets/Shaders/BuildingInterior.hlsl";
        ObjectCombineSettings settings;
        settings.name = "Shaders";
        settings.mergeMaterials = true;
        std::string report;
        Object* result = CombineObjects(scene, {plain, special}, settings, Folder, Assets, report);
        Require(result && MeshObjects(result).size() == 2);
    }

    std::printf("MaterialMerge: %d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
