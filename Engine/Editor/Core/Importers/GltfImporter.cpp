#include "Editor/Core/Importers/GltfImporter.h"
#include "Editor/Core/Importers/AssetJobControl.h"
#include "Editor/Core/Animation/AnimationClipMapping.h"

#include "Core/AssetRecord.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Animation/ModelAnimation.h"
#include "Core/Components/Animation/BoneGroup.h"
#include "Core/Model/Animation/DeformBones.h"
#include "Core/Model/Animation/RigAsset.h"
#include "Editor/Core/Importers/AnimationAssetWriter.h"
#include "Editor/Core/Importers/ControlRigImport.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/Json.h"
#include "Core/Serialization/SceneSerializer.h"

#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <unordered_map>
#include <limits>
#include <vector>

namespace Engine::Editor
{
namespace fs = std::filesystem;

namespace
{
std::string SafeName(std::string_view source, const std::string& fallback)
{
    std::string name(source);
    if (name.empty())
        name = fallback;
    for (char& c : name)
    {
        const unsigned char value = static_cast<unsigned char>(c);
        if (value < 32 || c == '<' || c == '>' || c == ':' || c == '"' ||
            c == '/' || c == '\\' || c == '|' || c == '?' || c == '*')
            c = '_';
    }
    while (!name.empty() && (name.back() == ' ' || name.back() == '.'))
        name.pop_back();
    return name.empty() ? fallback : name;
}

fs::path UniqueModelDirectory(const fs::path& assets, const std::string& base)
{
    fs::path candidate = assets / base;
    for (unsigned suffix = 2; fs::exists(candidate); ++suffix)
        candidate = assets / (base + " " + std::to_string(suffix));
    return candidate;
}

const char* MimeExtension(fastgltf::MimeType mime)
{
    switch (mime)
    {
    case fastgltf::MimeType::PNG: return ".png";
    case fastgltf::MimeType::JPEG: return ".jpg";
    case fastgltf::MimeType::DDS: return ".dds";
    case fastgltf::MimeType::KTX2: return ".ktx2";
    default: return ".bin";
    }
}

bool ExtractImage(
    const fastgltf::Asset& asset,
    const fastgltf::Image& image,
    const fs::path& output)
{
    std::vector<std::byte> bytes;
    bool found = false;
    std::visit(fastgltf::visitor {
        [&](const fastgltf::sources::Array& source)
        {
            bytes.assign(source.bytes.begin(), source.bytes.end());
            found = true;
        },
        [&](const fastgltf::sources::ByteView& source)
        {
            bytes.assign(source.bytes.begin(), source.bytes.end());
            found = true;
        },
        [&](const fastgltf::sources::BufferView& source)
        {
            const auto& view = asset.bufferViews[source.bufferViewIndex];
            const auto& buffer = asset.buffers[view.bufferIndex];
            std::visit(fastgltf::visitor {
                [&](const fastgltf::sources::Array& data)
                {
                    const size_t begin = view.byteOffset;
                    const size_t end = begin + view.byteLength;
                    if (end <= data.bytes.size())
                    {
                        bytes.assign(data.bytes.begin() + begin, data.bytes.begin() + end);
                        found = true;
                    }
                },
                [&](const fastgltf::sources::ByteView& data)
                {
                    const size_t begin = view.byteOffset;
                    const size_t end = begin + view.byteLength;
                    if (end <= data.bytes.size())
                    {
                        bytes.assign(data.bytes.begin() + begin, data.bytes.begin() + end);
                        found = true;
                    }
                },
                [](const auto&) {}
            }, buffer.data);
        },
        [&](const fastgltf::sources::URI& source)
        {
            if (!source.uri.isLocalPath())
                return;
            std::ifstream input(source.uri.fspath(), std::ios::binary);
            if (!input)
                return;
            const std::vector<char> raw{
                std::istreambuf_iterator<char>(input),
                std::istreambuf_iterator<char>()};
            bytes.resize(raw.size());
            std::transform(raw.begin(), raw.end(), bytes.begin(),
                [](char value) { return static_cast<std::byte>(
                    static_cast<unsigned char>(value)); });
            found = true;
        },
        [](const auto&) {}
    }, image.data);

    if (!found)
        return false;
    std::ofstream file(output, std::ios::binary);
    if (!file)
        return false;
    file.write(reinterpret_cast<const char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
    return file.good();
}

fastgltf::MimeType ImageMime(const fastgltf::Image& image)
{
    return std::visit(fastgltf::visitor {
        [](const fastgltf::sources::Array& source) { return source.mimeType; },
        [](const fastgltf::sources::Vector& source) { return source.mimeType; },
        [](const fastgltf::sources::ByteView& source) { return source.mimeType; },
        [](const fastgltf::sources::BufferView& source) { return source.mimeType; },
        [](const fastgltf::sources::URI& source) { return source.mimeType; },
        [](const auto&) { return fastgltf::MimeType::None; }
    }, image.data);
}

std::string ImageExtension(const fastgltf::Image& image)
{
    const char* mimeExtension = MimeExtension(ImageMime(image));
    if (*mimeExtension)
        return mimeExtension;
    return std::visit(fastgltf::visitor {
        [](const fastgltf::sources::URI& source)
        {
            std::string extension = source.uri.fspath().extension().string();
            std::transform(extension.begin(), extension.end(), extension.begin(),
                [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
            return extension;
        },
        [](const auto&) { return std::string{}; }
    }, image.data);
}

std::optional<size_t> TextureImageIndex(const fastgltf::Texture& texture)
{
    if (texture.imageIndex) return *texture.imageIndex;
    if (texture.basisuImageIndex) return *texture.basisuImageIndex;
    if (texture.ddsImageIndex) return *texture.ddsImageIndex;
    return std::nullopt;
}

std::vector<uint32_t> TriangleIndices(
    const fastgltf::Primitive& primitive,
    std::vector<uint32_t> source)
{
    if (primitive.type == fastgltf::PrimitiveType::Triangles)
        return source;

    std::vector<uint32_t> triangles;
    if (primitive.type == fastgltf::PrimitiveType::TriangleStrip)
    {
        for (size_t i = 2; i < source.size(); ++i)
        {
            if ((i & 1) == 0)
                triangles.insert(triangles.end(), { source[i - 2], source[i - 1], source[i] });
            else
                triangles.insert(triangles.end(), { source[i - 1], source[i - 2], source[i] });
        }
    }
    else if (primitive.type == fastgltf::PrimitiveType::TriangleFan)
    {
        for (size_t i = 2; i < source.size(); ++i)
            triangles.insert(triangles.end(), { source[0], source[i - 1], source[i] });
    }
    return triangles;
}

Engine::Core::Object* AddChild(Engine::Scene::Scene& scene, Engine::Core::Object* parent, const std::string& name)
{
    Engine::Core::Object* child = scene.AddObject(name);
    scene.SetParentLocal(child, parent);
    return child;
}

glm::vec3 QuaternionEuler(const glm::quat& q)
{
    const float sinX = 2.f * (q.w * q.x + q.y * q.z);
    const float cosX = 1.f - 2.f * (q.x * q.x + q.y * q.y);
    const float sinY = std::clamp(2.f * (q.w * q.y - q.z * q.x), -1.f, 1.f);
    const float sinZ = 2.f * (q.w * q.z + q.x * q.y);
    const float cosZ = 1.f - 2.f * (q.y * q.y + q.z * q.z);
    return { std::atan2(sinX, cosX), std::asin(sinY), std::atan2(sinZ, cosZ) };
}

struct ImportedPrimitiveRuntime
{
    std::vector<Engine::Model::MorphTarget> morphTargets;
};

// glTF has no place for the names of morph targets; Blender and others put them
// into the mesh's extras as "targetNames". By mesh; empty when there are none.
std::vector<std::vector<std::string>> ReadMorphNames(const fs::path& source)
{
    std::ifstream file(source, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    // A .glb starts with a header of 12 bytes, then the JSON's length, its type and the JSON.
    if (text.compare(0, 4, "glTF") == 0)
    {
        std::uint32_t length = 0;
        if (text.size() < 20) return {};
        std::memcpy(&length, text.data() + 12, sizeof(length));
        text = text.substr(20, length);
    }
    if (text.find("targetNames") == std::string::npos) return {};
    std::vector<std::vector<std::string>> result;
    const auto document = Engine::Serialization::JsonParse(text);
    const auto& meshes = document["meshes"];
    for (std::size_t mesh = 0; meshes.IsArray() && mesh < meshes.ArraySize(); ++mesh)
    {
        auto& names = result.emplace_back();
        const auto& given = meshes.ArrayAt(mesh)["extras"]["targetNames"];
        for (std::size_t name = 0; given.IsArray() && name < given.ArraySize(); ++name)
            names.push_back(given.ArrayAt(name).IsString() ? given.ArrayAt(name).AsString() : std::string());
    }
    return result;
}

// The hierarchy as the other importers have it.
std::vector<Engine::Model::ImportedNode> HierarchyOf(const fastgltf::Asset& asset)
{
    std::vector<Engine::Model::ImportedNode> nodes(asset.nodes.size());
    for (size_t index = 0; index < nodes.size(); ++index)
    {
        nodes[index].name = std::string(asset.nodes[index].name);
        for (const size_t child : asset.nodes[index].children)
            if (child < nodes.size()) nodes[child].parent = static_cast<int>(index);
        if (const auto* trs = std::get_if<fastgltf::TRS>(&asset.nodes[index].transform))
        {
            nodes[index].translation = { trs->translation.x(), trs->translation.y(), trs->translation.z() };
            nodes[index].rotation = glm::quat(trs->rotation.w(), trs->rotation.x(), trs->rotation.y(), trs->rotation.z());
            nodes[index].scale = { trs->scale.x(), trs->scale.y(), trs->scale.z() };
        }
    }
    return nodes;
}

void MoveInHierarchy(fastgltf::Asset& asset, const std::vector<Engine::Model::ImportedNode>& nodes,
    const std::vector<Engine::Model::DeformBones::Connection>& connections)
{
    const auto removeFrom = [](auto& children, size_t node)
    {
        size_t kept = 0;
        for (size_t child = 0; child < children.size(); ++child) if (children[child] != node) children[kept++] = children[child];
        children.resize(kept);
    };
    for (const auto& connection : connections)
    {
        for (auto& node : asset.nodes) removeFrom(node.children, connection.node);
        for (auto& scene : asset.scenes) removeFrom(scene.nodeIndices, connection.node);
        asset.nodes[connection.parent].children.emplace_back(connection.node);
        const auto& moved = nodes[connection.node];
        fastgltf::TRS trs;
        trs.translation = fastgltf::math::fvec3(moved.translation.x, moved.translation.y, moved.translation.z);
        trs.rotation = fastgltf::math::fquat(moved.rotation.x, moved.rotation.y, moved.rotation.z, moved.rotation.w);
        trs.scale = fastgltf::math::fvec3(moved.scale.x, moved.scale.y, moved.scale.z);
        asset.nodes[connection.node].transform = trs;
    }
}
}

Engine::Model::ModelImportResult GltfImporter::Import(
    const std::string& sourcePath,
    const std::string& assetsDirectory)
{
    Engine::Model::ModelImportResult result;
    fs::path output;
    fs::path normalizedAssets;
    const fs::path source = fs::path(sourcePath).lexically_normal();
    if (!fs::exists(source))
    {
        result.message = "glTF source file does not exist: " + source.string();
        return result;
    }

    try
    {
        AssetJobCheckpoint(0.04f);
        const std::string sourceModelName = SafeName(source.stem().string(), "Model");
        normalizedAssets = fs::path(assetsDirectory).lexically_normal();
        output = UniqueModelDirectory(normalizedAssets, sourceModelName);
        const std::string modelName = output.filename().string();
        const fs::path meshesDirectory = output / "Meshes";
        const fs::path materialsDirectory = output / "Materials";
        const fs::path texturesDirectory = output / "Textures";
        fs::create_directories(meshesDirectory);
        fs::create_directories(materialsDirectory);
        fs::create_directories(texturesDirectory);

        constexpr fastgltf::Extensions extensions =
            fastgltf::Extensions::KHR_mesh_quantization |
            fastgltf::Extensions::KHR_texture_transform |
            fastgltf::Extensions::KHR_texture_basisu |
            fastgltf::Extensions::MSFT_texture_dds |
            fastgltf::Extensions::KHR_materials_emissive_strength |
            fastgltf::Extensions::KHR_materials_unlit;
        fastgltf::Parser parser(extensions);
        auto input = fastgltf::GltfDataBuffer::FromPath(source);
        if (input.error() != fastgltf::Error::None)
            throw std::runtime_error(std::string(fastgltf::getErrorMessage(input.error())));

        constexpr fastgltf::Options options =
            fastgltf::Options::LoadExternalBuffers |
            fastgltf::Options::LoadExternalImages |
            fastgltf::Options::GenerateMeshIndices |
            fastgltf::Options::DecomposeNodeMatrices;
        auto loaded = parser.loadGltf(input.get(), source.parent_path(), options);
        if (loaded.error() != fastgltf::Error::None)
            throw std::runtime_error(std::string(fastgltf::getErrorMessage(loaded.error())));
        fastgltf::Asset asset = std::move(loaded.get());
        const auto morphNames = ReadMorphNames(source);

        std::vector<std::string> imagePaths(asset.images.size());
        for (size_t imageIndex = 0; imageIndex < asset.images.size(); ++imageIndex)
        {
            AssetJobCheckpoint(0.25f);
            const auto& image = asset.images[imageIndex];
            const std::string name = SafeName(
                image.name, "Texture " + std::to_string(imageIndex + 1));
            const fs::path path = texturesDirectory /
                (name + " " + std::to_string(imageIndex + 1) +
                 ImageExtension(image));
            if (!ExtractImage(asset, image, path))
                throw std::runtime_error("Could not extract texture " + std::to_string(imageIndex));
            Engine::Core::AssetRecord::Ensure(path, source,
                {
                    { "importer", std::string("gltf-image") },
                    { "imageIndex", static_cast<double>(imageIndex) }
                });
            imagePaths[imageIndex] = path.generic_string();
        }

        auto texturePath = [&](const auto& info) -> std::string
        {
            if (!info || info->textureIndex >= asset.textures.size())
                return {};
            const auto imageIndex = TextureImageIndex(asset.textures[info->textureIndex]);
            return imageIndex && *imageIndex < imagePaths.size() ? imagePaths[*imageIndex] : std::string{};
        };

        std::vector<std::string> materialPaths(asset.materials.size());
        for (size_t materialIndex = 0; materialIndex < asset.materials.size(); ++materialIndex)
        {
            AssetJobCheckpoint(0.35f);
            const auto& imported = asset.materials[materialIndex];
            Engine::Components::Material material;
            material.diffuseColor = {
                imported.pbrData.baseColorFactor.x(),
                imported.pbrData.baseColorFactor.y(),
                imported.pbrData.baseColorFactor.z()
            };
            material.emissiveColor = {
                imported.emissiveFactor.x(),
                imported.emissiveFactor.y(),
                imported.emissiveFactor.z()
            };
            material.metallicFactor = imported.pbrData.metallicFactor;
            material.roughnessFactor = imported.pbrData.roughnessFactor;
            material.baseColorAlpha = imported.pbrData.baseColorFactor.w();
            material.alphaCutoff = imported.alphaCutoff;
            material.doubleSided = imported.doubleSided;
            material.unlit = imported.unlit;
            switch (imported.alphaMode)
            {
            case fastgltf::AlphaMode::Mask: material.alphaMode = "Mask"; break;
            case fastgltf::AlphaMode::Blend: material.alphaMode = "Blend"; break;
            default: material.alphaMode = "Opaque"; break;
            }
            if (imported.normalTexture)
                material.normalScale = imported.normalTexture->scale;
            if (imported.occlusionTexture)
                material.occlusionStrength = imported.occlusionTexture->strength;
            material.SetBaseColorTexture(texturePath(imported.pbrData.baseColorTexture));
            material.SetMetallicRoughnessTexture(texturePath(imported.pbrData.metallicRoughnessTexture));
            material.SetNormalTexture(texturePath(imported.normalTexture));
            material.SetOcclusionTexture(texturePath(imported.occlusionTexture));
            material.SetEmissiveTexture(texturePath(imported.emissiveTexture));
            auto uvSet = [](const auto& info)
            {
                if (!info) return 0;
                const size_t selected = info->transform && info->transform->texCoordIndex
                    ? *info->transform->texCoordIndex : info->texCoordIndex;
                return static_cast<int>(std::min<size_t>(selected, 1));
            };
            material.baseColorUvSet = uvSet(imported.pbrData.baseColorTexture);
            material.metallicRoughnessUvSet = uvSet(imported.pbrData.metallicRoughnessTexture);
            material.normalUvSet = uvSet(imported.normalTexture);
            material.occlusionUvSet = uvSet(imported.occlusionTexture);
            material.emissiveUvSet = uvSet(imported.emissiveTexture);

            const std::string name = SafeName(
                imported.name, "Material " + std::to_string(materialIndex + 1));
            const fs::path path = materialsDirectory /
                (name + " " + std::to_string(materialIndex + 1) + ".material");
            if (!material.SaveToFile(path.string()))
                throw std::runtime_error("Could not save material: " + path.string());
            Engine::Core::AssetRecord::Ensure(path, source,
                {
                    { "importer", std::string("gltf-material") },
                    { "materialIndex", static_cast<double>(materialIndex) }
                });
            materialPaths[materialIndex] = path.generic_string();
        }

        Engine::Components::Material defaultMaterial;
        const fs::path defaultMaterialPath = materialsDirectory / "Default.material";
        if (!defaultMaterial.SaveToFile(defaultMaterialPath.string()))
            throw std::runtime_error("Could not save the default material");
        Engine::Core::AssetRecord::Ensure(defaultMaterialPath, source,
            { { "importer", std::string("gltf-default-material") } });

        std::vector<std::vector<std::string>> meshPaths(asset.meshes.size());
        std::vector<std::vector<ImportedPrimitiveRuntime>> meshRuntime(asset.meshes.size());
        for (size_t meshIndex = 0; meshIndex < asset.meshes.size(); ++meshIndex)
        {
            AssetJobCheckpoint(0.45f + 0.35f * static_cast<float>(meshIndex) /
                std::max<size_t>(1, asset.meshes.size()));
            const auto& importedMesh = asset.meshes[meshIndex];
            meshPaths[meshIndex].resize(importedMesh.primitives.size());
            meshRuntime[meshIndex].resize(importedMesh.primitives.size());
            for (size_t primitiveIndex = 0; primitiveIndex < importedMesh.primitives.size(); ++primitiveIndex)
            {
                const auto& primitive = importedMesh.primitives[primitiveIndex];
                if (primitive.type != fastgltf::PrimitiveType::Triangles &&
                    primitive.type != fastgltf::PrimitiveType::TriangleStrip &&
                    primitive.type != fastgltf::PrimitiveType::TriangleFan)
                    continue;

                const auto positionAttribute = primitive.findAttribute("POSITION");
                if (positionAttribute == primitive.attributes.end() || !primitive.indicesAccessor)
                    throw std::runtime_error("Mesh primitive is missing positions or indices");

                const auto& positionAccessor = asset.accessors[positionAttribute->accessorIndex];
                std::vector<fastgltf::math::fvec3> positions(positionAccessor.count);
                fastgltf::copyFromAccessor<fastgltf::math::fvec3>(
                    asset, positionAccessor, positions.data());

                std::vector<fastgltf::math::fvec3> normals(positionAccessor.count);
                std::vector<fastgltf::math::fvec2> texcoords(positionAccessor.count);
                std::vector<fastgltf::math::fvec2> texcoords1(positionAccessor.count);
                std::vector<fastgltf::math::fvec4> tangents(positionAccessor.count);
                std::vector<fastgltf::math::fvec4> colors(positionAccessor.count,
                    fastgltf::math::fvec4(1.f));
                std::vector<fastgltf::math::uvec4> jointData(positionAccessor.count);
                std::vector<fastgltf::math::fvec4> weightData(positionAccessor.count);
                std::vector<fastgltf::math::uvec4> jointData1(positionAccessor.count);
                std::vector<fastgltf::math::fvec4> weightData1(positionAccessor.count);
                bool hasNormals = false;
                bool hasTexcoords = false;
                bool hasTexcoords1 = false;
                bool hasTangents = false;
                bool hasColors = false;
                bool hasSkinData = false;
                bool hasSkinData1 = false;
                const auto normalAttribute = primitive.findAttribute("NORMAL");
                if (normalAttribute != primitive.attributes.end())
                {
                    const auto& normalAccessor = asset.accessors[normalAttribute->accessorIndex];
                    fastgltf::copyFromAccessor<fastgltf::math::fvec3>(
                        asset, normalAccessor, normals.data());
                    hasNormals = true;
                }
                const auto texcoordAttribute = primitive.findAttribute("TEXCOORD_0");
                if (texcoordAttribute != primitive.attributes.end())
                {
                    const auto& accessor = asset.accessors[texcoordAttribute->accessorIndex];
                    fastgltf::copyFromAccessor<fastgltf::math::fvec2>(
                        asset, accessor, texcoords.data());
                    hasTexcoords = true;
                }
                const auto texcoord1Attribute = primitive.findAttribute("TEXCOORD_1");
                if (texcoord1Attribute != primitive.attributes.end())
                {
                    fastgltf::copyFromAccessor<fastgltf::math::fvec2>(asset,
                        asset.accessors[texcoord1Attribute->accessorIndex], texcoords1.data());
                    hasTexcoords1 = true;
                }
                const auto tangentAttribute = primitive.findAttribute("TANGENT");
                if (tangentAttribute != primitive.attributes.end())
                {
                    const auto& accessor = asset.accessors[tangentAttribute->accessorIndex];
                    fastgltf::copyFromAccessor<fastgltf::math::fvec4>(
                        asset, accessor, tangents.data());
                    hasTangents = true;
                }
                const auto colorAttribute = primitive.findAttribute("COLOR_0");
                if (colorAttribute != primitive.attributes.end())
                {
                    const auto& accessor = asset.accessors[colorAttribute->accessorIndex];
                    if (accessor.type == fastgltf::AccessorType::Vec3)
                    {
                        std::vector<fastgltf::math::fvec3> rgb(positionAccessor.count);
                        fastgltf::copyFromAccessor<fastgltf::math::fvec3>(asset, accessor, rgb.data());
                        for (size_t i = 0; i < rgb.size(); ++i)
                            colors[i] = { rgb[i].x(), rgb[i].y(), rgb[i].z(), 1.f };
                    }
                    else
                        fastgltf::copyFromAccessor<fastgltf::math::fvec4>(asset, accessor, colors.data());
                    hasColors = true;
                }
                const auto jointsAttribute = primitive.findAttribute("JOINTS_0");
                const auto weightsAttribute = primitive.findAttribute("WEIGHTS_0");
                if (jointsAttribute != primitive.attributes.end() && weightsAttribute != primitive.attributes.end())
                {
                    fastgltf::copyFromAccessor<fastgltf::math::uvec4>(asset,
                        asset.accessors[jointsAttribute->accessorIndex], jointData.data());
                    fastgltf::copyFromAccessor<fastgltf::math::fvec4>(asset,
                        asset.accessors[weightsAttribute->accessorIndex], weightData.data());
                    hasSkinData = true;
                }
                const auto joints1Attribute = primitive.findAttribute("JOINTS_1");
                const auto weights1Attribute = primitive.findAttribute("WEIGHTS_1");
                if (joints1Attribute != primitive.attributes.end() && weights1Attribute != primitive.attributes.end())
                {
                    fastgltf::copyFromAccessor<fastgltf::math::uvec4>(asset,
                        asset.accessors[joints1Attribute->accessorIndex], jointData1.data());
                    fastgltf::copyFromAccessor<fastgltf::math::fvec4>(asset,
                        asset.accessors[weights1Attribute->accessorIndex], weightData1.data());
                    hasSkinData1 = true;
                }

                std::vector<std::vector<fastgltf::math::fvec3>> morphPositions(primitive.targets.size());
                std::vector<std::vector<fastgltf::math::fvec3>> morphNormals(primitive.targets.size());
                std::vector<std::vector<fastgltf::math::fvec3>> morphTangents(primitive.targets.size());
                for (size_t targetIndex = 0; targetIndex < primitive.targets.size(); ++targetIndex)
                {
                    auto copyTarget = [&](const char* semantic, auto& destination)
                    {
                        const auto attribute = primitive.findTargetAttribute(targetIndex, semantic);
                        if (attribute == primitive.targets[targetIndex].end()) return;
                        destination.resize(positionAccessor.count);
                        fastgltf::copyFromAccessor<fastgltf::math::fvec3>(asset,
                            asset.accessors[attribute->accessorIndex], destination.data());
                    };
                    copyTarget("POSITION", morphPositions[targetIndex]);
                    copyTarget("NORMAL", morphNormals[targetIndex]);
                    copyTarget("TANGENT", morphTangents[targetIndex]);
                }

                const auto& indexAccessor = asset.accessors[*primitive.indicesAccessor];
                std::vector<uint32_t> indices(indexAccessor.count);
                fastgltf::copyFromAccessor<uint32_t>(asset, indexAccessor, indices.data());
                indices = TriangleIndices(primitive, std::move(indices));

                std::vector<Engine::Model::AnimationVertex> vertices;
                vertices.reserve(indices.size());
                ImportedPrimitiveRuntime& runtime = meshRuntime[meshIndex][primitiveIndex];
                runtime.morphTargets.resize(primitive.targets.size());
                for (size_t target = 0; target < runtime.morphTargets.size(); ++target)
                {
                    if (meshIndex < morphNames.size() && target < morphNames[meshIndex].size()) runtime.morphTargets[target].name = morphNames[meshIndex][target];
                    if (runtime.morphTargets[target].name.empty()) runtime.morphTargets[target].name = "Morph " + std::to_string(target + 1);
                }
                for (uint32_t index : indices)
                {
                    if (index >= positions.size())
                        throw std::runtime_error("Mesh index is outside the position accessor");
                    Engine::Model::AnimationVertex vertex{};
                    vertex.pos[0] = positions[index].x();
                    vertex.pos[1] = positions[index].y();
                    vertex.pos[2] = positions[index].z();
                    if (hasNormals && index < normals.size())
                    {
                        vertex.normal[0] = normals[index].x();
                        vertex.normal[1] = normals[index].y();
                        vertex.normal[2] = normals[index].z();
                    }
                    if (hasTexcoords && index < texcoords.size())
                    {
                        vertex.uv[0] = texcoords[index].x();
                        vertex.uv[1] = texcoords[index].y();
                    }
                    if (hasTangents && index < tangents.size())
                    {
                        vertex.tangent[0] = tangents[index].x();
                        vertex.tangent[1] = tangents[index].y();
                        vertex.tangent[2] = tangents[index].z();
                        vertex.tangent[3] = tangents[index].w();
                    }
                    if (hasTexcoords1 && index < texcoords1.size())
                    {
                        vertex.uv1[0] = texcoords1[index].x(); vertex.uv1[1] = texcoords1[index].y();
                    }
                    if (hasColors && index < colors.size())
                    {
                        vertex.color[0] = colors[index].x(); vertex.color[1] = colors[index].y();
                        vertex.color[2] = colors[index].z(); vertex.color[3] = colors[index].w();
                    }
                    if (hasSkinData)
                    {
                        const auto& importedJoints = jointData[index];
                        const auto& importedWeights = weightData[index];
                        for (size_t influence = 0; influence < 4; ++influence)
                        {
                            vertex.joints0[influence] = static_cast<float>(importedJoints[influence]);
                            vertex.weights0[influence] = importedWeights[influence];
                        }
                    }
                    if (hasSkinData1)
                    {
                        const auto& importedJoints = jointData1[index];
                        const auto& importedWeights = weightData1[index];
                        for (size_t influence = 0; influence < 4; ++influence)
                        {
                            vertex.joints1[influence] = static_cast<float>(importedJoints[influence]);
                            vertex.weights1[influence] = importedWeights[influence];
                        }
                    }
                    float totalWeight = 0.f;
                    for (size_t influence = 0; influence < 4; ++influence)
                        totalWeight += vertex.weights0[influence] + vertex.weights1[influence];
                    if (hasSkinData && totalWeight > 0.f)
                        for (size_t influence = 0; influence < 4; ++influence)
                        {
                            vertex.weights0[influence] /= totalWeight;
                            vertex.weights1[influence] /= totalWeight;
                        }
                    else if (hasSkinData)
                        vertex.weights0[0] = 1.f;
                    vertices.push_back(vertex);
                    for (size_t targetIndex = 0; targetIndex < runtime.morphTargets.size(); ++targetIndex)
                    {
                        auto expanded = [index](const auto& source) { return index < source.size() ? glm::vec3(source[index].x(), source[index].y(), source[index].z()) : glm::vec3(0.f); };
                        runtime.morphTargets[targetIndex].positions.push_back(expanded(morphPositions[targetIndex]));
                        runtime.morphTargets[targetIndex].normals.push_back(expanded(morphNormals[targetIndex]));
                        runtime.morphTargets[targetIndex].tangents.push_back(expanded(morphTangents[targetIndex]));
                    }
                }

                if (!hasNormals)
                {
                    for (size_t i = 0; i + 2 < vertices.size(); i += 3)
                    {
                        const glm::vec3 a(
                            vertices[i].pos[0], vertices[i].pos[1], vertices[i].pos[2]);
                        const glm::vec3 b(
                            vertices[i + 1].pos[0], vertices[i + 1].pos[1], vertices[i + 1].pos[2]);
                        const glm::vec3 c(
                            vertices[i + 2].pos[0], vertices[i + 2].pos[1], vertices[i + 2].pos[2]);
                        glm::vec3 normal = glm::cross(b - a, c - a);
                        if (glm::length(normal) > 0.000001f)
                            normal = glm::normalize(normal);
                        for (size_t corner = 0; corner < 3; ++corner)
                        {
                            vertices[i + corner].normal[0] = normal.x;
                            vertices[i + corner].normal[1] = normal.y;
                            vertices[i + corner].normal[2] = normal.z;
                        }
                    }
                }

                const std::string meshName = SafeName(
                    importedMesh.name, "Mesh " + std::to_string(meshIndex + 1));
                const fs::path path = meshesDirectory /
                    (meshName + " " + std::to_string(meshIndex + 1) + "_" +
                     std::to_string(primitiveIndex + 1) + ".mesh");
                if (!Engine::Components::Mesh::SaveNativeFile(path.string(), vertices))
                    throw std::runtime_error("Could not save mesh: " + path.string());
                Engine::Core::AssetRecord::Ensure(path, source,
                    {
                        { "importer", std::string("gltf-mesh") },
                        { "meshIndex", static_cast<double>(meshIndex) },
                        { "primitiveIndex", static_cast<double>(primitiveIndex) }
                    });
                meshPaths[meshIndex][primitiveIndex] = path.generic_string();
            }
        }

        ::Engine::Scene::Scene prefabScene;
        Engine::Core::Object* prefabRoot = prefabScene.AddObject(modelName);

        // Skins are shared by every primitive that references the glTF skin.
        // Keeping them on the prefab root also gives animation and deformation
        // a single stable place from which to resolve node identities.
        for (size_t skinIndex = 0; skinIndex < asset.skins.size(); ++skinIndex)
        {
            const auto& importedSkin = asset.skins[skinIndex];
            Engine::Components::Skeleton* skeleton =
                prefabRoot->AddComponent<Engine::Components::Skeleton>();
            skeleton->skinIndex = static_cast<unsigned>(skinIndex);
            for (size_t joint : importedSkin.joints)
                skeleton->jointNodes.push_back(static_cast<unsigned>(joint));
            skeleton->inverseBindMatrices.assign(importedSkin.joints.size(), glm::mat4(1.f));
            if (importedSkin.inverseBindMatrices)
            {
                const auto& accessor = asset.accessors[*importedSkin.inverseBindMatrices];
                std::vector<fastgltf::math::fmat4x4> matrices(accessor.count);
                fastgltf::copyFromAccessor<fastgltf::math::fmat4x4>(asset, accessor, matrices.data());
                skeleton->inverseBindMatrices.resize(matrices.size());
                for (size_t matrixIndex = 0; matrixIndex < matrices.size(); ++matrixIndex)
                    for (glm::length_t column = 0; column < 4; ++column)
                        for (glm::length_t row = 0; row < 4; ++row)
                            skeleton->inverseBindMatrices[matrixIndex][column][row] = matrices[matrixIndex][column][row];
            }
        }
        if (!asset.skins.empty())
        {
            auto* rootSkeleton = prefabRoot->GetComponent<Engine::Components::Skeleton>();
            for (const auto& skin : asset.skins)
                for (size_t node : skin.joints)
                {
                    const unsigned index = static_cast<unsigned>(node);
                    if (std::find(rootSkeleton->rootBoneNodes.begin(),
                            rootSkeleton->rootBoneNodes.end(), index) ==
                        rootSkeleton->rootBoneNodes.end())
                        rootSkeleton->rootBoneNodes.push_back(index);
                }
        }

        Engine::Components::AnimationManager* manager = asset.animations.empty()
            ? nullptr : prefabRoot->AddComponent<Engine::Components::AnimationManager>();
        if (manager) manager->clips.reserve(asset.animations.size());
        for (size_t animationIndex = 0; animationIndex < asset.animations.size(); ++animationIndex)
        {
            AssetJobCheckpoint(0.82f);
            const auto& importedAnimation = asset.animations[animationIndex];
            Engine::Model::AnimationClip animation;
            animation.clipName = importedAnimation.name.empty()
                ? "Animation " + std::to_string(animationIndex + 1)
                : std::string(importedAnimation.name);
            for (const auto& importedChannel : importedAnimation.channels)
            {
                if (!importedChannel.nodeIndex || importedChannel.samplerIndex >= importedAnimation.samplers.size())
                    continue;
                const auto& sampler = importedAnimation.samplers[importedChannel.samplerIndex];
                const auto& inputAccessor = asset.accessors[sampler.inputAccessor];
                const auto& outputAccessor = asset.accessors[sampler.outputAccessor];
                Engine::Model::AnimationChannel channel;
                channel.nodeIndex = static_cast<unsigned>(*importedChannel.nodeIndex);
                switch (importedChannel.path)
                {
                case fastgltf::AnimationPath::Rotation: channel.path = Engine::Model::AnimationChannel::Path::Rotation; channel.valueWidth = 4; break;
                case fastgltf::AnimationPath::Scale: channel.path = Engine::Model::AnimationChannel::Path::Scale; channel.valueWidth = 3; break;
                case fastgltf::AnimationPath::Weights:
                {
                    channel.path = Engine::Model::AnimationChannel::Path::Weights;
                    const size_t splineFactor = sampler.interpolation == fastgltf::AnimationInterpolation::CubicSpline ? 3 : 1;
                    channel.valueWidth = inputAccessor.count > 0
                        ? static_cast<unsigned>(outputAccessor.count / (inputAccessor.count * splineFactor)) : 0;
                    break;
                }
                default: channel.path = Engine::Model::AnimationChannel::Path::Translation; channel.valueWidth = 3; break;
                }
                switch (sampler.interpolation)
                {
                case fastgltf::AnimationInterpolation::Step: channel.interpolation = Engine::Model::AnimationChannel::Interpolation::Step; break;
                case fastgltf::AnimationInterpolation::CubicSpline: channel.interpolation = Engine::Model::AnimationChannel::Interpolation::CubicSpline; break;
                default: channel.interpolation = Engine::Model::AnimationChannel::Interpolation::Linear; break;
                }
                channel.times.resize(inputAccessor.count);
                fastgltf::copyFromAccessor<float>(asset, inputAccessor, channel.times.data());
                if (!channel.times.empty()) animation.duration = std::max(animation.duration, channel.times.back());
                if (channel.path == Engine::Model::AnimationChannel::Path::Weights)
                {
                    channel.values.resize(outputAccessor.count);
                    fastgltf::copyFromAccessor<float>(asset, outputAccessor, channel.values.data());
                }
                else if (channel.valueWidth == 4)
                {
                    std::vector<fastgltf::math::fvec4> values(outputAccessor.count);
                    fastgltf::copyFromAccessor<fastgltf::math::fvec4>(asset, outputAccessor, values.data());
                    channel.values.reserve(values.size() * 4);
                    for (const auto& value : values)
                        channel.values.insert(channel.values.end(), { value.x(), value.y(), value.z(), value.w() });
                }
                else
                {
                    std::vector<fastgltf::math::fvec3> values(outputAccessor.count);
                    fastgltf::copyFromAccessor<fastgltf::math::fvec3>(asset, outputAccessor, values.data());
                    channel.values.reserve(values.size() * 3);
                    for (const auto& value : values)
                        channel.values.insert(channel.values.end(), { value.x(), value.y(), value.z() });
                }
                animation.channels.push_back(std::move(channel));
            }
            manager->clips.push_back(std::move(animation));
        }
        if (manager) manager->clip = manager->clips.front().clipName;

        auto hierarchy = HierarchyOf(asset);
        // With the rig that moves them, loose bones are where they belong.
        const auto connections = ControlRigImport::Beside(source) ? std::vector<Engine::Model::DeformBones::Connection>{} :
            Engine::Model::DeformBones::FindLoose(hierarchy);
        if (!connections.empty())
        {
            std::vector<Engine::Model::DeformBones::Motion> motions;
            if (manager) for (auto& clip : manager->clips) motions.push_back({ &clip.channels });
            Engine::Model::DeformBones::Connect(hierarchy, connections, motions);
            MoveInHierarchy(asset, hierarchy, connections);
        }

        ::Engine::Components::Model* modelComponent =
            prefabRoot->AddComponent<::Engine::Components::Model>();
        struct BoneBinding
        {
            unsigned skin = 0;
            unsigned node = 0;
            int palette = -1;
            int parentPalette = -1;
        };
        std::vector<int> parentNodes(asset.nodes.size(), -1);
        for (size_t parentIndex = 0; parentIndex < asset.nodes.size();
            ++parentIndex)
            for (size_t childIndex : asset.nodes[parentIndex].children)
                if (childIndex < parentNodes.size())
                    parentNodes[childIndex] = static_cast<int>(parentIndex);
        std::vector<std::vector<BoneBinding>> boneBindings(asset.nodes.size());
        for (size_t skinIndex = 0; skinIndex < asset.skins.size(); ++skinIndex)
        {
            const auto& joints = asset.skins[skinIndex].joints;
            std::unordered_map<size_t, int> paletteByNode;
            for (size_t palette = 0; palette < joints.size(); ++palette)
                paletteByNode[joints[palette]] = static_cast<int>(palette);
            for (size_t palette = 0; palette < joints.size(); ++palette)
            {
                const size_t nodeIndex = joints[palette];
                if (nodeIndex >= boneBindings.size())
                    continue;
                int parentPalette = -1;
                for (int parent = parentNodes[nodeIndex]; parent >= 0;
                    parent = parentNodes[static_cast<size_t>(parent)])
                {
                    const auto found = paletteByNode.find(
                        static_cast<size_t>(parent));
                    if (found != paletteByNode.end())
                    {
                        parentPalette = found->second;
                        break;
                    }
                }
                boneBindings[nodeIndex].push_back({
                    static_cast<unsigned>(skinIndex),
                    static_cast<unsigned>(nodeIndex),
                    static_cast<int>(palette), parentPalette });
            }
        }
        std::function<void(size_t, Engine::Core::Object*)> importNode =
            [&](size_t nodeIndex, Engine::Core::Object* parent)
        {
            const auto& node = asset.nodes[nodeIndex];
            Engine::Core::Object* object = AddChild(prefabScene, parent,
                SafeName(node.name, "Node " + std::to_string(nodeIndex + 1)));
            modelComponent->BindNode(static_cast<unsigned>(nodeIndex), object);
            for (const BoneBinding& binding : boneBindings[nodeIndex])
            {
                Engine::Components::AnimationBone* bone =
                    object->AddComponent<Engine::Components::AnimationBone>();
                bone->skinIndex = binding.skin;
                bone->nodeIndex = binding.node;
                bone->paletteIndex = binding.palette;
                bone->parentPaletteIndex = binding.parentPalette;
                bone->hierarchyRoot = binding.parentPalette < 0;
                if (bone->hierarchyRoot)
                {
                    auto* group = object->AddComponent<Engine::Components::BoneGroup>();
                    group->skinIndex = binding.skin;
                }
            }
            if (const auto* trs = std::get_if<fastgltf::TRS>(&node.transform))
            {
                object->transform.position = {
                    trs->translation.x(), trs->translation.y(), trs->translation.z()
                };
                object->transform.scale = {
                    trs->scale.x(), trs->scale.y(), trs->scale.z()
                };
                const glm::quat rotation(
                    trs->rotation.w(), trs->rotation.x(),
                    trs->rotation.y(), trs->rotation.z());
                object->transform.rotation = QuaternionEuler(rotation);
            }

            if (node.meshIndex && *node.meshIndex < asset.meshes.size())
            {
                const size_t meshIndex = *node.meshIndex;
                const auto& importedMesh = asset.meshes[meshIndex];
                for (size_t primitiveIndex = 0;
                    primitiveIndex < importedMesh.primitives.size(); ++primitiveIndex)
                {
                    if (meshPaths[meshIndex][primitiveIndex].empty())
                        continue;
                    Engine::Core::Object* target = importedMesh.primitives.size() == 1
                        ? object
                        : AddChild(prefabScene, object,
                            "Primitive " + std::to_string(primitiveIndex + 1));
                    Engine::Components::Mesh* mesh = target->AddComponent<Engine::Components::Mesh>();
                    mesh->LoadFromFile(meshPaths[meshIndex][primitiveIndex]);

                    ImportedPrimitiveRuntime& runtime = meshRuntime[meshIndex][primitiveIndex];
                    if (!runtime.morphTargets.empty())
                    {
                        const auto& defaults = !node.weights.empty() ? node.weights : importedMesh.weights;
                        std::vector<float> weights(runtime.morphTargets.size(), 0.f);
                        for (size_t i = 0; i < std::min(defaults.size(), weights.size()); ++i)
                            weights[i] = static_cast<float>(defaults[i]);
                        mesh->SetMorphData(static_cast<unsigned>(nodeIndex),
                            runtime.morphTargets, std::move(weights));
                    }
                    if (node.skinIndex || !runtime.morphTargets.empty())
                    {
                        Engine::Components::SkinnedMesh* deformer = target->AddComponent<Engine::Components::SkinnedMesh>();
                        deformer->skinIndex = node.skinIndex ? static_cast<int>(*node.skinIndex) : -1;
                    }

                    const auto& primitive = importedMesh.primitives[primitiveIndex];
                    const std::string materialPath =
                        primitive.materialIndex && *primitive.materialIndex < materialPaths.size()
                        ? materialPaths[*primitive.materialIndex]
                        : defaultMaterialPath.generic_string();
                    Engine::Components::Material* material = target->AddComponent<Engine::Components::Material>();
                    if (!material->LoadFromFile(materialPath))
                        throw std::runtime_error("Could not load generated material");
                }
            }

            for (size_t child : node.children)
                importNode(child, object);
        };

        if (!asset.scenes.empty())
        {
            const size_t sceneIndex = asset.defaultScene.value_or(0);
            if (sceneIndex >= asset.scenes.size())
                throw std::runtime_error("Default scene index is invalid");
            for (size_t nodeIndex : asset.scenes[sceneIndex].nodeIndices)
                importNode(nodeIndex, prefabRoot);
        }
        else
        {
            std::vector<bool> isChild(asset.nodes.size(), false);
            for (const auto& node : asset.nodes)
                for (size_t child : node.children)
                    if (child < isChild.size()) isChild[child] = true;
            for (size_t nodeIndex = 0; nodeIndex < asset.nodes.size(); ++nodeIndex)
                if (!isChild[nodeIndex])
                    importNode(nodeIndex, prefabRoot);
        }

        const fs::path prefabPath = output / (modelName + ".prefab");
        // Its clips are saved with the model's own below.
        const std::string rigNote = ControlRigImport::Add(*prefabRoot, source, output);
        manager = prefabRoot->GetComponent<Engine::Components::AnimationManager>();
        if (manager)
            for (auto& clip : manager->clips)
                for (auto& channel : clip.channels)
                    channel.targetPath = AnimationClipMapping::NodePath(
                        *modelComponent, channel.nodeIndex);
        for (auto* component : prefabRoot->Components)
            if (auto* skeleton = dynamic_cast<Engine::Components::Skeleton*>(component))
            {
                const fs::path rigPath = output / (modelName + "_skin_" +
                    std::to_string(skeleton->skinIndex) + ".rig");
                auto rig = Engine::Model::RigAsset::Capture(prefabScene,
                    *skeleton);
                if (auto previous = Engine::Model::RigAsset::Load(rigPath.string());
                    previous && previous->joints.size() == rig.joints.size())
                {
                    bool sameNodes = true;
                    for (size_t joint = 0; joint < rig.joints.size(); ++joint)
                        sameNodes &= previous->joints[joint].nodeIndex ==
                            rig.joints[joint].nodeIndex &&
                            previous->joints[joint].name == rig.joints[joint].name;
                    if (sameNodes)
                    {
                        rig.controls = previous->controls;
                        rig.humanoid = previous->humanoid;
                        rig.poses = previous->poses;
                        rig.symmetryPairs = previous->symmetryPairs;
                    }
                }
                rig.prefabPath = prefabPath.generic_string();
                if (manager)
                    WriteImportedAnimations(rig, *manager, *modelComponent,
                        rigPath, prefabPath, source);
                if (!rig.Save(rigPath.string()))
                    throw std::runtime_error("Could not save rig: " + rigPath.string());
                skeleton->rigPath = rigPath.generic_string();
                if (manager) manager->rigPaths.push_back(skeleton->rigPath);
                Engine::Core::AssetRecord::Ensure(rigPath, source,
                    { { "importer", std::string("gltf-rig") },
                      { "skinIndex", static_cast<double>(skeleton->skinIndex) } });
            }

        AssetJobCheckpoint(0.97f);
        if (manager) manager->RefreshRigClips();
        if (!Engine::Serialization::SceneSerializer::SavePrefab(*prefabRoot, prefabPath.string()))
            throw std::runtime_error("Could not save prefab: " + prefabPath.string());
        Engine::Core::AssetRecord::Ensure(prefabPath, source,
            {
                { "importer", std::string("gltf") },
                { "loadExternalBuffers", true },
                { "loadExternalImages", true },
                { "generateMeshIndices", true },
                { "decomposeNodeMatrices", true }
            });

        result.success = true;
        result.prefabPath = prefabPath.generic_string();
        result.outputDirectory = output.generic_string();
        result.message = "Imported " + source.filename().string();
        result.note = rigNote.empty() ? Engine::Model::DeformBones::Describe(connections.size()) : rigNote;
        return result;
    }
    catch (const std::exception& error)
    {
        std::error_code cleanupError;
        if (!output.empty() && output.parent_path().lexically_normal() == normalizedAssets)
            fs::remove_all(output, cleanupError);
        result.message = error.what();
        return result;
    }
}
}
