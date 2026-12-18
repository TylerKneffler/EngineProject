#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Lod/LodPathListEditor.h"
#include "Core/Serialization/PrefabLod.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Mesh/Impostor.h"
#include "Core/Scene/Object.h"
#include "Core/Serialization/Json.h"
#include "Core/Inspection/IInspectorUi.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <unordered_map>

namespace Engine::Components
{
Material::Material()
{
    SetTypeName(COMPONENT_TYPE_NAME(Material));
    RegisterEditorFieldGroup("shader", "Shader");
    RegisterField("diffuse", diffuseColor, "Colors");
    RegisterField("useVertexColors", useVertexColors, "Colors");
    RegisterField("textureFilter", textureFilter, "Textures");
    RegisterFieldTooltip("textureFilter", "Smooth, or Nearest: each texel a hard square, for pixel art.");
    RegisterField("ambient", ambientColor, "Colors");
    RegisterField("specular", specularColor, "Colors");
    RegisterField("emissiveColor", emissiveColor, "Colors");
    RegisterField("shininess", shininess, "Surface");
    RegisterField("specularModel", specularModel, "Surface");
    RegisterField("baseColorAlpha", baseColorAlpha, "Surface");
    RegisterField("baseColorTextureTint", baseColorTextureTint, "Colors");
    RegisterField("baseColorTextureTintAlpha", baseColorTextureTintAlpha, "Colors");
    RegisterField("edgeWidth", edgeWidth, "MMD");
    RegisterField("edgeEnabled", edgeEnabled, "MMD");
    RegisterField("sphereMode", sphereMode, "MMD");
    RegisterField("builtinToon", builtinToon, "MMD");
    RegisterField("alphaMode", alphaMode, "Surface");
    RegisterField("alphaCutoff", alphaCutoff, "Surface");
    RegisterField("alphaCoverageTransmission", alphaCoverageTransmission, "Alpha");
    RegisterField("alphaEdgeFade", alphaEdgeFade, "Alpha");
    RegisterField("triplanarScale", triplanarScale, "PBR");
    RegisterField("facadeBays", facadeBays, "PBR");
    RegisterField("facadeStoreys", facadeStoreys, "PBR");
    RegisterField("facadeTintVariation", facadeTintVariation, "PBR");
    RegisterField("vertexAlphaMasksTextures", vertexAlphaMasksTextures, "PBR");
    RegisterField("weathering", weathering, "PBR");
    RegisterField("groundOverlayPaint", groundOverlayPaint, "PBR");
    RegisterField("foliageColorVariation", foliageColorVariation, "Alpha");
    RegisterField("foliageTranslucency", foliageTranslucency, "Alpha");
    RegisterField("foliageCrownScatter", foliageCrownScatter, "Alpha");
    RegisterField("foliageSpecular", foliageSpecular, "Alpha");
    RegisterField("impostorBillboard", impostorBillboard, "Alpha");
    RegisterField("doubleSided", doubleSided, "Surface");
    RegisterField("shaderUsesTime", shaderUsesTime, "Surface");
    RegisterField("overrideTextureLod", overrideTextureLod, "Texture LOD");
    RegisterField("textureLodEnabled", textureLod.enabled, "Texture LOD");
    RegisterField("textureLodNearDistance", textureLod.nearDistance, "Texture LOD");
    RegisterField("textureLodFarDistance", textureLod.farDistance, "Texture LOD");
    RegisterField("textureLodMipBias", textureLod.mipBias, "Texture LOD");
    RegisterField("textureLodSimplifyShading", textureLod.simplifyShading, "Texture LOD");
    RegisterField("textureLodDisableAlphaAtFar", textureLod.disableAlphaAtFar, "Texture LOD");
    RegisterField("textureLodAlphaMipBias", textureLod.alphaMipBias, "Texture LOD");
    RegisterField("castsShadows", castsShadows, "Shadows");
    RegisterField("shadowCasterOnly", shadowCasterOnly, "Shadows");
    RegisterField("unlit", unlit, "Surface");
    RegisterField("lightingChannels", lightingChannels, "Lighting");
    RegisterField("metallicFactor", metallicFactor, "PBR");
    RegisterField("roughnessFactor", roughnessFactor, "PBR");
    RegisterField("subsurfaceEnabled", subsurfaceEnabled, "Subsurface");
    RegisterField("subsurfaceWeight", subsurfaceWeight, "Subsurface");
    RegisterField("subsurfaceRadius", subsurfaceRadius, "Subsurface");
    RegisterField("subsurfaceColor", subsurfaceColor, "Subsurface");
    RegisterField("subsurfaceThickness", subsurfaceThickness, "Subsurface");
    RegisterField("subsurfaceTransmission", subsurfaceTransmission, "Subsurface");
    RegisterField("environmentDiffuseStrength", environmentDiffuseStrength, "PBR");
    RegisterField("occlusionStrength", occlusionStrength, "PBR");
    RegisterField("reflectionStrength", reflectionStrength, "Reflections");
    RegisterField("glassFresnel", glassFresnel, "Reflections");
    RegisterField("interiorEnabled", interiorEnabled, "Interior");
    RegisterField("interiorRoomDepth", interiorRoomDepth, "Interior");
    RegisterField("interiorLitShare", interiorLitShare, "Interior");
    RegisterField("interiorLightBrightness", interiorLightBrightness, "Interior");
    RegisterField("interiorDaylight", interiorDaylight, "Interior");
    RegisterField("interiorBlur", interiorBlur, "Interior");
    RegisterField("interiorBlindShare", interiorBlindShare, "Interior");
    RegisterField("interiorFurniture", interiorFurniture, "Interior");
    RegisterField("interiorTransmission", interiorTransmission, "Interior");
    RegisterField("useCustomReflectionEnvironment", useCustomReflectionEnvironment, "Reflections");
    RegisterField("reflectionEnvironmentTexture", reflectionEnvironmentTexture, "Reflections");
    RegisterField("reflectionEnvironmentExposure", reflectionEnvironmentExposure, "Reflections");
    RegisterField("reflectionEnvironmentRotation", reflectionEnvironmentRotation, "Reflections");
    RegisterField("normalScale", normalScale, "Height and Normal", false);
    RegisterField("heightScale", heightScale, "Height and Normal", false);
    RegisterField("heightIsDepth", heightIsDepth, "Height and Normal", false);
    RegisterField("parallaxSelfShadow", parallaxSelfShadow, "Height and Normal", false);
    RegisterField("parallaxShadowStrength", parallaxShadowStrength, "Height and Normal", false);
    RegisterField("parallaxClampUv", parallaxClampUv, "Height and Normal", false);
    RegisterField("parallaxDepthOffset", parallaxDepthOffset, "Height and Normal", false);
    RegisterField("terrainHeightBlendStrength", terrainHeightBlendStrength,
        "Terrain", false);
    RegisterField("terrainMacroColor", terrainMacroColor, "Terrain", false);
    RegisterField("terrainUvScale", terrainUvScale, "Terrain", false);
    RegisterField("terrainRegularTiling", terrainRegularTiling, "Terrain", false);
    RegisterField("lushTint", lushTint, "Terrain", false);
    RegisterField("lushStrength", lushStrength, "Terrain", false);
    RegisterField("heightMinSteps", heightMinSteps, "Height and Normal", false);
    RegisterField("heightMaxSteps", heightMaxSteps, "Height and Normal", false);
    RegisterField("baseColorUvSet", baseColorUvSet, "Texture Coordinates", false);
    RegisterField("metallicRoughnessUvSet", metallicRoughnessUvSet, "Texture Coordinates", false);
    RegisterField("normalUvSet", normalUvSet, "Texture Coordinates", false);
    RegisterField("occlusionUvSet", occlusionUvSet, "Texture Coordinates", false);
    RegisterField("emissiveUvSet", emissiveUvSet, "Texture Coordinates", false);
    RegisterField("heightUvSet", heightUvSet, "Texture Coordinates", false);
    RegisterEditorFieldGroup("materialAsset", "Asset Link", false);
    RegisterEditorFieldGroup("baseColorTexture", "Textures");
    RegisterEditorFieldGroup("sphereTexture", "Textures");
    RegisterEditorFieldGroup("toonTexture", "Textures");
    RegisterEditorFieldGroup("metallicRoughnessTexture", "Textures");
    RegisterEditorFieldGroup("normalTexture", "Textures");
    RegisterEditorFieldGroup("heightTexture", "Textures");
    RegisterEditorFieldGroup("occlusionTexture", "Textures");
    RegisterEditorFieldGroup("emissiveTexture", "Textures");
    RegisterEditorFieldGroup("subsurfaceThicknessTexture", "Subsurface");
}

namespace
{
#ifndef ENGINE_ASSETS_PATH
#define ENGINE_ASSETS_PATH "Engine/Core/Assets/"
#endif

    std::string ReadSurfaceShader(const Material::JsonValue& value)
    {
        if (value.Has("shader")) return value["shader"].AsString();
        // Older files stored ordered draw passes. Preserve the first enabled
        // surface; overlays are not additional material surfaces.
        const auto& list = value["shaders"];
        for (size_t i = 0; i < list.ArraySize(); ++i)
        {
            const auto& entry = list.ArrayAt(i);
            if (entry.IsString()) return entry.AsString();
            if (entry.IsObject() && (!entry.Has("enabled") || entry["enabled"].AsBool()))
                return entry["path"].AsString();
        }
        return {};
    }

    Engine::Serialization::JsonValue J3(const glm::vec3& v)
    {
        return Engine::Serialization::JsonValue::MakeArray()
            .Push(Engine::Serialization::JsonValue(v.x))
            .Push(Engine::Serialization::JsonValue(v.y))
            .Push(Engine::Serialization::JsonValue(v.z));
    }
    glm::vec3 from3(const Engine::Serialization::JsonValue& v, glm::vec3 def = {})
    {
        if (!v.IsArray() || v.ArraySize() < 3) return def;
        return { v.ArrayAt(0).AsFloat(), v.ArrayAt(1).AsFloat(), v.ArrayAt(2).AsFloat() };
    }
    Engine::Serialization::JsonValue J4(const glm::vec4& v)
    {
        return J3(glm::vec3(v)).Push(Engine::Serialization::JsonValue(v.w));
    }
    glm::vec4 from4(const Engine::Serialization::JsonValue& v, glm::vec4 def)
    {
        if (!v.IsArray() || v.ArraySize() < 4) return def;
        return { v.ArrayAt(0).AsFloat(), v.ArrayAt(1).AsFloat(),
            v.ArrayAt(2).AsFloat(), v.ArrayAt(3).AsFloat() };
    }

    std::string ResolveTexturePathUncached(
        const std::string& materialPath,
        const std::string& texturePath, bool& found)
    {
        found = true;
        const std::filesystem::path requested(texturePath);
        const std::string resolved = Mesh::ResolveFilePath(texturePath);
        if (std::filesystem::exists(resolved))
            return resolved;
        if (requested.is_absolute())
            return requested.lexically_normal().generic_string();
        const std::filesystem::path projectAssets("Assets");
        const std::filesystem::path relativeAsset =
            requested.lexically_relative(projectAssets);
        if (!relativeAsset.empty() && *relativeAsset.begin() != "..")
        {
            const std::filesystem::path engineAsset =
                std::filesystem::path(ENGINE_ASSETS_PATH) / relativeAsset;
            if (std::filesystem::exists(engineAsset))
                return engineAsset.lexically_normal().generic_string();
        }
        const std::filesystem::path besideMaterial =
            std::filesystem::path(materialPath).parent_path() / requested;
        if (std::filesystem::exists(besideMaterial))
            return besideMaterial.lexically_normal().generic_string();
        found = false;
        return requested.lexically_normal().generic_string();
    }

    // Cached like Mesh::ResolveFilePath: every material of every prefab instance resolves its
    // textures, each asking the filesystem up to four times (~8 % of the simulation thread
    // while city cells streamed in, 2026-12-04). A path that found its file keeps its answer;
    // one that did not is asked again after a second.
    std::string ResolveTexturePath(
        const std::string& materialPath,
        const std::string& texturePath)
    {
        if (texturePath.empty())
            return {};
        struct Entry { std::string resolved; bool found = false; std::chrono::steady_clock::time_point checked{}; };
        static std::mutex mutex;
        static std::unordered_map<std::string, Entry> cache;
        // Only a relative path that misses elsewhere depends on the material's folder.
        const std::string key = std::filesystem::path(materialPath).parent_path().generic_string() + '|' + texturePath;
        const auto now = std::chrono::steady_clock::now();
        {
            std::lock_guard lock(mutex);
            const auto hit = cache.find(key);
            if (hit != cache.end() && (hit->second.found || now - hit->second.checked < std::chrono::seconds(1)))
                return hit->second.resolved;
        }
        bool found = false;
        std::string resolved = ResolveTexturePathUncached(materialPath, texturePath, found);
        std::lock_guard lock(mutex);
        cache[key] = Entry{resolved, found, now};
        return resolved;
    }

    std::string ResolveTexturePath(const std::string& texturePath)
    {
        return ResolveTexturePath({}, texturePath);
    }
}

namespace
{
// Parsed material files by path. Ground cover gives every new tile its own
// Material loaded from the field's file: reading, resolving and parsing it
// each time was ~0.8 % of the simulation thread while moving (2026-11-28).
// A file is looked at again at most once a second (its modification time),
// so edits still show. The tree is shared read-only: copying it was most of
// a cached load (2026-12-07).
struct MaterialFileCache
{
    struct Entry
    {
        std::shared_ptr<const Engine::Serialization::JsonValue> root;
        std::filesystem::file_time_type written{};
        std::chrono::steady_clock::time_point checked{};
    };
    std::mutex mutex;
    std::unordered_map<std::string, Entry> entries;
    static MaterialFileCache& Get() { static MaterialFileCache cache; return cache; }
};

std::shared_ptr<const Engine::Serialization::JsonValue> ParseMaterialFile(const std::string& path)
{
    auto& [mutex, cache] = MaterialFileCache::Get();
    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard lock(mutex);
        const auto found = cache.find(path);
        if (found != cache.end() && now - found->second.checked < std::chrono::seconds(1))
            return found->second.root;
    }
    // Scenes store project-relative paths ("Assets/Materials/x.material");
    // resolve them like textures and meshes instead of against the CWD.
    const std::string resolved = ResolveTexturePath(path);
    std::error_code error;
    const auto written = std::filesystem::last_write_time(resolved, error);
    {
        std::lock_guard lock(mutex);
        const auto found = cache.find(path);
        if (found != cache.end() && !error && found->second.written == written)
        {
            found->second.checked = now;
            return found->second.root;
        }
    }
    auto root = std::make_shared<const Engine::Serialization::JsonValue>(
        Engine::Serialization::JsonParseFile(resolved));
    std::lock_guard lock(mutex);
    auto& entry = cache[path];
    entry.root = root;
    entry.written = error ? std::filesystem::file_time_type{} : written;
    entry.checked = now;
    return root;
}
}

namespace
{
// The texture keys of a material file and their colour space (the setters').
const std::pair<const char*, bool> kMaterialTextureKeys[] = {
    {"baseColorTexture", true}, {"sphereTexture", true}, {"toonTexture", true},
    {"metallicRoughnessTexture", false}, {"normalTexture", false}, {"heightTexture", false},
    {"occlusionTexture", false}, {"emissiveTexture", true}, {"subsurfaceThicknessTexture", false},
};
}

void Material::InvalidateFiles()
{
    auto& files = MaterialFileCache::Get();
    std::lock_guard lock(files.mutex);
    files.entries.clear();
}

void Material::PrewarmFile(const std::string& path)
{
    try
    {
        // What LoadFromFile's texture setters will ask: both path lookups and
        // the texture's cache entry, so they hit (each first lookup asks the
        // filesystem, ~0.1 ms of CPU, 2026-12-07).
        const auto root = ParseMaterialFile(path);
        for (const auto& [name, srgb] : kMaterialTextureKeys)
            if (root->Has(name))
                if (const auto resolved = ResolveTexturePath(path, (*root)[name].AsString()); !resolved.empty())
                    Texture::Acquire(ResolveTexturePath(resolved), srgb);
    }
    catch (...) {}   // LoadFromFile reports it
}

bool Material::LoadFromFile(const std::string& path)
{
    try
    {
        const auto parsed = ParseMaterialFile(path);
        const JsonValue& root = *parsed;
        overrideTextureLod = false;
        textureLod = {};
        shader = ReadSurfaceShader(root);
        shaderError.clear();
        baseColorTexture.reset();
        metallicRoughnessTexture.reset();
        normalTexture.reset();
        heightTexture.reset();
        occlusionTexture.reset();
        emissiveTexture.reset();
        subsurfaceThicknessTexture.reset();
        reflectionEnvironmentMap.reset();
        useCustomReflectionEnvironment = false;
        reflectionEnvironmentTexture.clear();
        reflectionEnvironmentExposure = 0.f;
        reflectionEnvironmentRotation = 0.f;
        castsShadows = true;
        shadowCasterOnly = false;
        subsurfaceEnabled = false;
        subsurfaceWeight = 0.f;
        subsurfaceRadius = { 0.004f, 0.002f, 0.001f };
        subsurfaceColor = { 1.f, 0.45f, 0.35f };
        subsurfaceThickness = 0.f;
        subsurfaceTransmission = 0.f;
        specularModel = "MetallicRoughness";
        edgeColor = glm::vec4(0.f);
        edgeWidth = 0.f;
        edgeEnabled = false;
        sphereTint = glm::vec4(1.f);
        toonTint = glm::vec4(1.f);
        sphereMode = 0;
        builtinToon = -1;
        sphereTexture.reset();
        toonTexture.reset();
        diffuseColor = from3(root["baseColor"], diffuseColor);
        useVertexColors = !root.Has("useVertexColors") || root["useVertexColors"].AsBool();
        ambientColor = from3(root["ambientColor"], ambientColor);
        specularColor = from3(root["specularColor"], specularColor);
        emissiveColor = from3(root["emissive"], emissiveColor);
        if (root.Has("shininess")) shininess = root["shininess"].AsFloat();
        if (root.Has("specularModel")) specularModel = root["specularModel"].AsString();
        else if (root.Has("useMmdSpecular"))
            specularModel = (root["useMmdSpecular"].AsBool() ||
                root["useMmdSpecular"].AsString() == "true")
                ? "BlinnPhong" : "MetallicRoughness";
        if (root.Has("metallic")) metallicFactor = root["metallic"].AsFloat();
        if (root.Has("roughness")) roughnessFactor = root["roughness"].AsFloat();
        if (root.Has("subsurfaceEnabled")) subsurfaceEnabled = root["subsurfaceEnabled"].AsBool();
        if (root.Has("subsurfaceWeight")) subsurfaceWeight = root["subsurfaceWeight"].AsFloat();
        subsurfaceRadius = from3(root["subsurfaceRadius"], subsurfaceRadius);
        subsurfaceColor = from3(root["subsurfaceColor"], subsurfaceColor);
        if (root.Has("subsurfaceThickness")) subsurfaceThickness = root["subsurfaceThickness"].AsFloat();
        if (root.Has("subsurfaceTransmission")) subsurfaceTransmission = root["subsurfaceTransmission"].AsFloat();
        if (root.Has("environmentDiffuseStrength")) environmentDiffuseStrength = root["environmentDiffuseStrength"].AsFloat();
        if (root.Has("reflectionStrength")) reflectionStrength = root["reflectionStrength"].AsFloat();
        if (root.Has("glassFresnel")) glassFresnel = root["glassFresnel"].AsBool();
        if (root.Has("interiorEnabled")) interiorEnabled = root["interiorEnabled"].AsBool();
        if (root.Has("interiorRoomDepth")) interiorRoomDepth = root["interiorRoomDepth"].AsFloat();
        if (root.Has("interiorLitShare")) interiorLitShare = root["interiorLitShare"].AsFloat();
        if (root.Has("interiorLightBrightness")) interiorLightBrightness = root["interiorLightBrightness"].AsFloat();
        if (root.Has("interiorDaylight")) interiorDaylight = root["interiorDaylight"].AsFloat();
        if (root.Has("interiorBlur")) interiorBlur = root["interiorBlur"].AsFloat();
        if (root.Has("interiorBlindShare")) interiorBlindShare = root["interiorBlindShare"].AsFloat();
        if (root.Has("interiorFurniture")) interiorFurniture = root["interiorFurniture"].AsFloat();
        if (root.Has("interiorTransmission")) interiorTransmission = root["interiorTransmission"].AsFloat();
        if (root.Has("useCustomReflectionEnvironment")) useCustomReflectionEnvironment = root["useCustomReflectionEnvironment"].AsBool();
        if (root.Has("reflectionEnvironmentExposure")) reflectionEnvironmentExposure = root["reflectionEnvironmentExposure"].AsFloat();
        if (root.Has("reflectionEnvironmentRotation")) reflectionEnvironmentRotation = root["reflectionEnvironmentRotation"].AsFloat();
        if (root.Has("baseColorAlpha")) baseColorAlpha = root["baseColorAlpha"].AsFloat();
        baseColorTextureTint = from3(root["baseColorTextureTint"],
            baseColorTextureTint);
        if (root.Has("baseColorTextureTintAlpha"))
            baseColorTextureTintAlpha = root["baseColorTextureTintAlpha"].AsFloat();
        edgeColor = from4(root["edgeColor"], edgeColor);
        if (root.Has("edgeWidth")) edgeWidth = root["edgeWidth"].AsFloat();
        if (root.Has("edgeEnabled")) edgeEnabled = root["edgeEnabled"].AsBool();
        sphereTint = from4(root["sphereTint"], sphereTint);
        toonTint = from4(root["toonTint"], toonTint);
        if (root.Has("sphereMode")) sphereMode = root["sphereMode"].AsInt();
        if (root.Has("builtinToon")) builtinToon = root["builtinToon"].AsInt();
        if (root.Has("alphaMode")) alphaMode = root["alphaMode"].AsString();
        if (root.Has("alphaCutoff")) alphaCutoff = root["alphaCutoff"].AsFloat();
        alphaCoverageTransmission = root.Has("alphaCoverageTransmission")
            ? root["alphaCoverageTransmission"].AsFloat() : 0.f;
        alphaEdgeFade = root.Has("alphaEdgeFade") ? root["alphaEdgeFade"].AsFloat() : 0.f;
        triplanarScale = root.Has("triplanarScale") ? std::max(0.f, root["triplanarScale"].AsFloat()) : 0.f;
        facadeBays = root.Has("facadeBays") ? std::max(0.f, root["facadeBays"].AsFloat()) : 0.f;
        facadeStoreys = root.Has("facadeStoreys") ? std::max(0.f, root["facadeStoreys"].AsFloat()) : 0.f;
        facadeTintVariation = root.Has("facadeTintVariation")
            ? std::clamp(root["facadeTintVariation"].AsFloat(), 0.f, .5f) : 0.f;
        vertexAlphaMasksTextures = root.Has("vertexAlphaMasksTextures") && root["vertexAlphaMasksTextures"].AsBool();
        weathering = root.Has("weathering") ? std::clamp(root["weathering"].AsFloat(), 0.f, 2.f) : 0.f;
        groundOverlayPaint = root.Has("groundOverlayPaint") && root["groundOverlayPaint"].AsBool();
        foliageColorVariation = root.Has("foliageColorVariation")
            ? std::clamp(root["foliageColorVariation"].AsFloat(), 0.f, 1.f) : 0.f;
        foliageTranslucency = root.Has("foliageTranslucency")
            ? std::clamp(root["foliageTranslucency"].AsFloat(), 0.f, 2.f) : 0.f;
        foliageCrownScatter = root.Has("foliageCrownScatter")
            ? std::clamp(root["foliageCrownScatter"].AsFloat(), 0.f, 1.f) : 1.f;
        foliageSpecular = root.Has("foliageSpecular")
            ? std::clamp(root["foliageSpecular"].AsFloat(), 0.f, 1.f) : 1.f;
        impostorBillboard = root.Has("impostorBillboard") && root["impostorBillboard"].AsBool();
        if (root.Has("overrideTextureLod")) overrideTextureLod = root["overrideTextureLod"].AsBool();
        if (root.Has("textureLodEnabled")) textureLod.enabled = root["textureLodEnabled"].AsBool();
        if (root.Has("textureLodNearDistance")) textureLod.nearDistance = root["textureLodNearDistance"].AsFloat();
        if (root.Has("textureLodFarDistance")) textureLod.farDistance = root["textureLodFarDistance"].AsFloat();
        if (root.Has("textureLodMipBias")) textureLod.mipBias = root["textureLodMipBias"].AsFloat();
        if (root.Has("textureLodSimplifyShading")) textureLod.simplifyShading = root["textureLodSimplifyShading"].AsBool();
        if (root.Has("textureLodDisableAlphaAtFar")) textureLod.disableAlphaAtFar = root["textureLodDisableAlphaAtFar"].AsBool();
        if (root.Has("textureLodAlphaMipBias")) textureLod.alphaMipBias = root["textureLodAlphaMipBias"].AsFloat();
        if (root.Has("normalScale")) normalScale = root["normalScale"].AsFloat();
        if (root.Has("heightScale")) heightScale = root["heightScale"].AsFloat();
        if (root.Has("heightIsDepth")) heightIsDepth = root["heightIsDepth"].AsBool();
        if (root.Has("parallaxSelfShadow")) parallaxSelfShadow = root["parallaxSelfShadow"].AsBool();
        if (root.Has("parallaxShadowStrength"))
            parallaxShadowStrength = root["parallaxShadowStrength"].AsFloat();
        if (root.Has("parallaxClampUv")) parallaxClampUv = root["parallaxClampUv"].AsBool();
        textureFilter = root.Has("textureFilter") && root["textureFilter"].AsString() == "Nearest" ? "Nearest" : "Smooth";
        if (root.Has("parallaxDepthOffset"))
            parallaxDepthOffset = root["parallaxDepthOffset"].AsBool();
        if (root.Has("terrainHeightBlendStrength"))
            terrainHeightBlendStrength = root["terrainHeightBlendStrength"].AsFloat();
        terrainMacroColor = from3(root["terrainMacroColor"], terrainMacroColor);
        if (root.Has("terrainUvScale")) terrainUvScale = root["terrainUvScale"].AsFloat();
        if (root.Has("terrainRegularTiling")) terrainRegularTiling = root["terrainRegularTiling"].AsBool();
        lushTint = from3(root["lushTint"], lushTint);
        if (root.Has("lushStrength")) lushStrength = root["lushStrength"].AsFloat();
        if (root.Has("heightMinSteps")) heightMinSteps = root["heightMinSteps"].AsFloat();
        if (root.Has("heightMaxSteps")) heightMaxSteps = root["heightMaxSteps"].AsFloat();
        if (root.Has("occlusionStrength")) occlusionStrength = root["occlusionStrength"].AsFloat();
        if (root.Has("doubleSided")) doubleSided = root["doubleSided"].AsBool();
        shaderUsesTime = root.Has("shaderUsesTime") && root["shaderUsesTime"].AsBool();
        if (root.Has("castsShadows")) castsShadows = root["castsShadows"].AsBool();
        shadowCasterOnly = root.Has("shadowCasterOnly") && root["shadowCasterOnly"].AsBool();
        if (root.Has("unlit")) unlit = root["unlit"].AsBool();
        if (root.Has("lightingChannels")) lightingChannels = root["lightingChannels"].AsInt();
        if (root.Has("baseColorUvSet")) baseColorUvSet = root["baseColorUvSet"].AsInt();
        if (root.Has("metallicRoughnessUvSet")) metallicRoughnessUvSet = root["metallicRoughnessUvSet"].AsInt();
        if (root.Has("normalUvSet")) normalUvSet = root["normalUvSet"].AsInt();
        if (root.Has("occlusionUvSet")) occlusionUvSet = root["occlusionUvSet"].AsInt();
        if (root.Has("emissiveUvSet")) emissiveUvSet = root["emissiveUvSet"].AsInt();
        if (root.Has("heightUvSet")) heightUvSet = root["heightUvSet"].AsInt();
        if (root.Has("baseColorTexture")) SetBaseColorTexture(
            ResolveTexturePath(path, root["baseColorTexture"].AsString()));
        if (root.Has("sphereTexture")) SetSphereTexture(
            ResolveTexturePath(path, root["sphereTexture"].AsString()));
        if (root.Has("toonTexture")) SetToonTexture(
            ResolveTexturePath(path, root["toonTexture"].AsString()));
        if (root.Has("metallicRoughnessTexture")) SetMetallicRoughnessTexture(
            ResolveTexturePath(path, root["metallicRoughnessTexture"].AsString()));
        if (root.Has("normalTexture")) SetNormalTexture(
            ResolveTexturePath(path, root["normalTexture"].AsString()));
        if (root.Has("heightTexture")) SetHeightTexture(
            ResolveTexturePath(path, root["heightTexture"].AsString()));
        if (root.Has("occlusionTexture")) SetOcclusionTexture(
            ResolveTexturePath(path, root["occlusionTexture"].AsString()));
        if (root.Has("emissiveTexture")) SetEmissiveTexture(
            ResolveTexturePath(path, root["emissiveTexture"].AsString()));
        if (root.Has("subsurfaceThicknessTexture")) SetSubsurfaceThicknessTexture(
            ResolveTexturePath(path, root["subsurfaceThicknessTexture"].AsString()));
        if (root.Has("reflectionEnvironmentTexture")) SetReflectionEnvironmentTexture(
            ResolveTexturePath(path, root["reflectionEnvironmentTexture"].AsString()));
        Validate();
        m_filePath = path;
        return true;
    }
    catch (...)
    {
        return false;
    }
}

Material::JsonValue Material::FileData(bool everything) const
{
    JsonValue root = JsonValue::MakeObject();
    root.Set("version", JsonValue(1));
    root.Set("shader", JsonValue(shader));
    root.Set("baseColor", J3(diffuseColor));
    root.Set("useVertexColors", JsonValue(useVertexColors));
    root.Set("ambientColor", J3(ambientColor));
    root.Set("specularColor", J3(specularColor));
    root.Set("emissive", J3(emissiveColor));
    root.Set("shininess", JsonValue(shininess));
    root.Set("specularModel", JsonValue(specularModel));
    root.Set("metallic", JsonValue(metallicFactor));
    root.Set("roughness", JsonValue(roughnessFactor));
    root.Set("subsurfaceEnabled", JsonValue(subsurfaceEnabled));
    root.Set("subsurfaceWeight", JsonValue(subsurfaceWeight));
    root.Set("subsurfaceRadius", J3(subsurfaceRadius));
    root.Set("subsurfaceColor", J3(subsurfaceColor));
    root.Set("subsurfaceThickness", JsonValue(subsurfaceThickness));
    root.Set("subsurfaceTransmission", JsonValue(subsurfaceTransmission));
    root.Set("environmentDiffuseStrength", JsonValue(environmentDiffuseStrength));
    root.Set("reflectionStrength", JsonValue(reflectionStrength));
    if (everything || glassFresnel) root.Set("glassFresnel", JsonValue(glassFresnel));
    root.Set("interiorEnabled", JsonValue(interiorEnabled));
    root.Set("interiorRoomDepth", JsonValue(interiorRoomDepth));
    root.Set("interiorLitShare", JsonValue(interiorLitShare));
    root.Set("interiorLightBrightness", JsonValue(interiorLightBrightness));
    root.Set("interiorDaylight", JsonValue(interiorDaylight));
    root.Set("interiorBlur", JsonValue(interiorBlur));
    root.Set("interiorBlindShare", JsonValue(interiorBlindShare));
    root.Set("interiorFurniture", JsonValue(interiorFurniture));
    root.Set("interiorTransmission", JsonValue(interiorTransmission));
    root.Set("useCustomReflectionEnvironment", JsonValue(useCustomReflectionEnvironment));
    root.Set("reflectionEnvironmentTexture", JsonValue(reflectionEnvironmentTexture));
    root.Set("reflectionEnvironmentExposure", JsonValue(reflectionEnvironmentExposure));
    root.Set("reflectionEnvironmentRotation", JsonValue(reflectionEnvironmentRotation));
    root.Set("baseColorAlpha", JsonValue(baseColorAlpha));
    root.Set("baseColorTextureTint", J3(baseColorTextureTint));
    root.Set("baseColorTextureTintAlpha", JsonValue(baseColorTextureTintAlpha));
    root.Set("edgeColor", J4(edgeColor));
    root.Set("edgeWidth", JsonValue(edgeWidth));
    root.Set("edgeEnabled", JsonValue(edgeEnabled));
    root.Set("sphereTint", J4(sphereTint));
    root.Set("toonTint", J4(toonTint));
    root.Set("sphereMode", JsonValue(sphereMode));
    root.Set("builtinToon", JsonValue(builtinToon));
    root.Set("sphereTexture", JsonValue(TexturePath(sphereTexture)));
    root.Set("toonTexture", JsonValue(TexturePath(toonTexture)));
    root.Set("alphaMode", JsonValue(alphaMode));
    root.Set("alphaCutoff", JsonValue(alphaCutoff));
    if (everything || alphaCoverageTransmission != 0.f)
        root.Set("alphaCoverageTransmission", JsonValue(alphaCoverageTransmission));
    if (everything || alphaEdgeFade != 0.f) root.Set("alphaEdgeFade", JsonValue(alphaEdgeFade));
    if (everything || triplanarScale > 0.f) root.Set("triplanarScale", JsonValue(triplanarScale));
    if (everything || facadeBays > 0.f) root.Set("facadeBays", JsonValue(facadeBays));
    if (everything || facadeStoreys > 0.f) root.Set("facadeStoreys", JsonValue(facadeStoreys));
    if (everything || facadeTintVariation > 0.f) root.Set("facadeTintVariation", JsonValue(facadeTintVariation));
    if (everything || vertexAlphaMasksTextures) root.Set("vertexAlphaMasksTextures", JsonValue(vertexAlphaMasksTextures));
    if (everything || weathering > 0.f) root.Set("weathering", JsonValue(weathering));
    if (everything || groundOverlayPaint) root.Set("groundOverlayPaint", JsonValue(groundOverlayPaint));
    if (everything || foliageColorVariation > 0.f)
        root.Set("foliageColorVariation", JsonValue(foliageColorVariation));
    if (everything || foliageTranslucency > 0.f)
        root.Set("foliageTranslucency", JsonValue(foliageTranslucency));
    if (everything || foliageCrownScatter < 1.f)
        root.Set("foliageCrownScatter", JsonValue(foliageCrownScatter));
    if (everything || foliageSpecular < 1.f)
        root.Set("foliageSpecular", JsonValue(foliageSpecular));
    if (everything || impostorBillboard) root.Set("impostorBillboard", JsonValue(impostorBillboard));
    root.Set("overrideTextureLod", JsonValue(overrideTextureLod));
    root.Set("textureLodEnabled", JsonValue(textureLod.enabled));
    root.Set("textureLodNearDistance", JsonValue(textureLod.nearDistance));
    root.Set("textureLodFarDistance", JsonValue(textureLod.farDistance));
    root.Set("textureLodMipBias", JsonValue(textureLod.mipBias));
    root.Set("textureLodSimplifyShading", JsonValue(textureLod.simplifyShading));
    root.Set("textureLodDisableAlphaAtFar", JsonValue(textureLod.disableAlphaAtFar));
    root.Set("textureLodAlphaMipBias", JsonValue(textureLod.alphaMipBias));
    root.Set("normalScale", JsonValue(normalScale));
    root.Set("heightScale", JsonValue(heightScale));
    if (everything || heightIsDepth) root.Set("heightIsDepth", JsonValue(heightIsDepth));
    if (everything || parallaxSelfShadow) root.Set("parallaxSelfShadow", JsonValue(parallaxSelfShadow));
    if (everything || parallaxSelfShadow || parallaxShadowStrength != 1.f)
        root.Set("parallaxShadowStrength", JsonValue(parallaxShadowStrength));
    if (everything || parallaxClampUv) root.Set("parallaxClampUv", JsonValue(parallaxClampUv));
    if (everything || textureFilter != "Smooth") root.Set("textureFilter", JsonValue(textureFilter));
    if (everything || parallaxDepthOffset) root.Set("parallaxDepthOffset", JsonValue(parallaxDepthOffset));
    root.Set("terrainHeightBlendStrength", JsonValue(terrainHeightBlendStrength));
    root.Set("terrainMacroColor", J3(terrainMacroColor));
    if (everything || terrainUvScale != 1.f) root.Set("terrainUvScale", JsonValue(terrainUvScale));
    if (everything || terrainRegularTiling) root.Set("terrainRegularTiling", JsonValue(terrainRegularTiling));
    // Written when changed, so other materials save as before.
    if (everything || lushTint != glm::vec3(.72f, .92f, .55f)) root.Set("lushTint", J3(lushTint));
    if (everything || lushStrength != 1.f) root.Set("lushStrength", JsonValue(lushStrength));
    root.Set("heightMinSteps", JsonValue(heightMinSteps));
    root.Set("heightMaxSteps", JsonValue(heightMaxSteps));
    root.Set("occlusionStrength", JsonValue(occlusionStrength));
    root.Set("doubleSided", JsonValue(doubleSided));
    if (everything || shaderUsesTime) root.Set("shaderUsesTime", JsonValue(shaderUsesTime));
    root.Set("castsShadows", JsonValue(castsShadows));
    if (everything || shadowCasterOnly) root.Set("shadowCasterOnly", JsonValue(shadowCasterOnly));
    root.Set("unlit", JsonValue(unlit));
    root.Set("lightingChannels", JsonValue(lightingChannels));
    root.Set("baseColorUvSet", JsonValue(baseColorUvSet));
    root.Set("metallicRoughnessUvSet", JsonValue(metallicRoughnessUvSet));
    root.Set("normalUvSet", JsonValue(normalUvSet));
    root.Set("occlusionUvSet", JsonValue(occlusionUvSet));
    root.Set("emissiveUvSet", JsonValue(emissiveUvSet));
    root.Set("heightUvSet", JsonValue(heightUvSet));
    if (everything || baseColorTexture) root.Set("baseColorTexture", JsonValue(TexturePath(baseColorTexture)));
    if (everything || metallicRoughnessTexture) root.Set("metallicRoughnessTexture", JsonValue(TexturePath(metallicRoughnessTexture)));
    if (everything || normalTexture) root.Set("normalTexture", JsonValue(TexturePath(normalTexture)));
    if (everything || heightTexture) root.Set("heightTexture", JsonValue(TexturePath(heightTexture)));
    if (everything || occlusionTexture) root.Set("occlusionTexture", JsonValue(TexturePath(occlusionTexture)));
    if (everything || emissiveTexture) root.Set("emissiveTexture", JsonValue(TexturePath(emissiveTexture)));
    if (everything || subsurfaceThicknessTexture) root.Set("subsurfaceThicknessTexture",
        JsonValue(TexturePath(subsurfaceThicknessTexture)));
    return root;
}

bool Material::SaveToFile(const std::string& path) const
{
    std::ofstream file(path);
    if (!file)
        return false;
    file << JsonWrite(FileData());
    file.close();
    InvalidateFiles();
    return file.good();
}

std::string Material::TexturePath(const std::shared_ptr<Texture>& texture)
{
    return texture ? texture->GetFilePath() : std::string{};
}

std::vector<std::filesystem::path> Material::ShaderSearchPaths(const std::string& path) const
{
    if(path.empty()) return {};
    const std::filesystem::path requested(path);
    std::vector<std::filesystem::path> result{requested};
    const auto generic=requested.generic_string();
    constexpr std::string_view marker="Engine/Core/Assets/";
    if(const auto root=generic.find(marker);root!=std::string::npos)
        result.push_back(std::filesystem::path(ENGINE_ASSETS_PATH)/generic.substr(root+marker.size()));
    const auto relative=requested.lexically_relative(std::filesystem::path("Assets"));
    if(!relative.empty() && *relative.begin()!="..")
        result.push_back(std::filesystem::path(ENGINE_ASSETS_PATH)/relative);
    if(!requested.is_absolute())
        result.push_back(std::filesystem::path(m_filePath).parent_path()/requested);
    return result;
}

std::string Material::ResolveShaderPath(const std::string& path) const
{
    if(path.empty()) return {};
    for(const auto& candidate:ShaderSearchPaths(path))
    {
        std::error_code error;
        if(std::filesystem::exists(candidate,error)) return candidate.lexically_normal().generic_string();
    }
    return std::filesystem::path(path).lexically_normal().generic_string();
}

bool Material::DrawShaderProperties(Engine::Core::IInspectorUi& ui, const void* context)
{
    ui.PushId("surfaceShader");
    bool changed = DrawAssetPathPicker(ui, context ? context : this,
        "surfaceShader", "Shader file", "shader", shader);
    char buffer[4096]{};
    snprintf(buffer, sizeof(buffer), "%s", shader.c_str());
    if (ui.InputTextSubmit("Asset path", buffer, sizeof(buffer)))
    {
        std::string extension = std::filesystem::path(buffer).extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (!buffer[0] || extension == ".hlsl") { shader = buffer; changed = true; }
    }
    if (!shader.empty() && ui.Button("Use default shader")) { shader.clear(); changed = true; }
    if (!shaderError.empty()) ui.Label(shaderError.c_str());
    ui.PopId();
    return changed;
}

void Material::SetSphereTexture(const std::string& path)
{
    sphereTexture = path.empty() ? nullptr :
        Texture::Acquire(ResolveTexturePath(path), true);
}

void Material::SetToonTexture(const std::string& path)
{
    toonTexture = path.empty() ? nullptr :
        Texture::Acquire(ResolveTexturePath(path), true);
}

void Material::SetBaseColorTexture(const std::string& path)
{
    baseColorTexture = path.empty() ? nullptr :
        Texture::Acquire(ResolveTexturePath(path), true);
}

void Material::SetMetallicRoughnessTexture(const std::string& path)
{
    metallicRoughnessTexture = path.empty() ? nullptr :
        Texture::Acquire(ResolveTexturePath(path), false);
}

void Material::SetNormalTexture(const std::string& path)
{
    normalTexture = path.empty() ? nullptr :
        Texture::Acquire(ResolveTexturePath(path), false);
}

void Material::SetHeightTexture(const std::string& path)
{
    heightTexture = path.empty() ? nullptr :
        Texture::Acquire(ResolveTexturePath(path), false);
}

void Material::SetOcclusionTexture(const std::string& path)
{
    occlusionTexture = path.empty() ? nullptr :
        Texture::Acquire(ResolveTexturePath(path), false);
}

void Material::SetEmissiveTexture(const std::string& path)
{
    emissiveTexture = path.empty() ? nullptr :
        Texture::Acquire(ResolveTexturePath(path), true);
}

void Material::SetSubsurfaceThicknessTexture(const std::string& path)
{
    subsurfaceThicknessTexture = path.empty() ? nullptr :
        Texture::Acquire(ResolveTexturePath(path), false);
}

void Material::SetReflectionEnvironmentTexture(const std::string& path)
{
    reflectionEnvironmentTexture = ResolveTexturePath(path);
    reflectionEnvironmentMap = reflectionEnvironmentTexture.empty() ? nullptr :
        Texture::Acquire(reflectionEnvironmentTexture, false);
    if (reflectionEnvironmentMap) reflectionEnvironmentMap->RetainPixelsForCpu();
}

bool Material::NeedsShaderPrewarm(const ShaderPrewarmEpoch& epoch, bool terrain) const
{
    if (shader.empty()) return false;
    return !m_shaderPrewarm.valid || !(m_shaderPrewarm.epoch == epoch) ||
        m_shaderPrewarm.terrain != terrain || m_shaderPrewarm.shader != shader ||
        m_shaderPrewarm.file != m_filePath;
}

void Material::MarkShaderPrewarmed(const ShaderPrewarmEpoch& epoch, bool terrain)
{
    m_shaderPrewarm.epoch = epoch;
    m_shaderPrewarm.terrain = terrain;
    m_shaderPrewarm.shader = shader;
    m_shaderPrewarm.file = m_filePath;
    m_shaderPrewarm.valid = true;
}

bool Material::NeedsTexturePreparation(const IGraphicsProvider* graphicsProvider) const
{
    if (!m_texturesCached || m_preparedTextureProvider != graphicsProvider) return true;
    if (!reflectionEnvironmentTexture.empty() &&
        (!reflectionEnvironmentMap ||
            reflectionEnvironmentMap->GetFilePath() != reflectionEnvironmentTexture))
        return true;
    const std::array<const Texture*,10> textures={baseColorTexture.get(), metallicRoughnessTexture.get(),
        normalTexture.get(), heightTexture.get(), occlusionTexture.get(), emissiveTexture.get(),
        subsurfaceThicknessTexture.get(), sphereTexture.get(), toonTexture.get(), reflectionEnvironmentMap.get()};
    if (!std::equal(textures.begin(), textures.end(), m_preparedTextures.begin())) return true;
    return !std::all_of(textures.begin(), textures.end(), [&](const Texture* texture) {
        return !texture || texture->IsPreparedFor(graphicsProvider);
    });
}

void Material::PrepareTextures(IGraphicsProvider* graphicsProvider)
{
    if (!reflectionEnvironmentTexture.empty() &&
        (!reflectionEnvironmentMap ||
            reflectionEnvironmentMap->GetFilePath() != reflectionEnvironmentTexture))
        SetReflectionEnvironmentTexture(reflectionEnvironmentTexture);
    const std::array<Texture*,10> textures={baseColorTexture.get(), metallicRoughnessTexture.get(),
        normalTexture.get(), heightTexture.get(), occlusionTexture.get(), emissiveTexture.get(),
        subsurfaceThicknessTexture.get(), sphereTexture.get(), toonTexture.get(), reflectionEnvironmentMap.get()};
    const bool resident=std::all_of(textures.begin(),textures.end(),[&](const Texture* texture) {
        return !texture || texture->IsPreparedFor(graphicsProvider);
    });
    if(m_texturesCached && m_preparedTextureProvider==graphicsProvider &&
        std::equal(textures.begin(),textures.end(),m_preparedTextures.begin()) && resident) return;
    // Raw pointers avoid copying ten shared owners every render preparation.
    // Pending, failed, replaced or invalidated resources still visit QueuePrepare.
    for(auto* texture:textures)
        if(texture) texture->QueuePrepare(graphicsProvider);
    std::copy(textures.begin(),textures.end(),m_preparedTextures.begin());
    m_preparedTextureProvider=graphicsProvider;
    m_texturesCached=resident;
}

MaterialAlphaMode Material::GetAlphaMode() const
{
    // Validation and authored assets use these canonical names. Avoid copying
    // and locale-folding them for every frame item, camera draw and shadow draw.
    // Keep the tolerant path for public-field edits and older mixed-case assets.
    if (alphaMode == "Opaque") return MaterialAlphaMode::Opaque;
    if (alphaMode == "Mask") return MaterialAlphaMode::Mask;
    if (alphaMode == "Blend") return MaterialAlphaMode::Blend;
    std::string mode = alphaMode;
    std::transform(mode.begin(), mode.end(), mode.begin(),
        [](unsigned char value)
        {
            return static_cast<char>(std::tolower(value));
        });
    if (mode == "mask")
        return MaterialAlphaMode::Mask;
    if (mode == "blend")
        return MaterialAlphaMode::Blend;
    return MaterialAlphaMode::Opaque;
}

void Material::Validate()
{
    // Public fields can change without configuration notifications. Keep this
    // normalized-input snapshot in sync with every clamp below.
    const auto captureFloats=[&] { return std::array<float,43>{
        metallicFactor, roughnessFactor, subsurfaceWeight,
        subsurfaceRadius[0], subsurfaceRadius[1], subsurfaceRadius[2],
        subsurfaceColor[0], subsurfaceColor[1], subsurfaceColor[2],
        subsurfaceThickness, subsurfaceTransmission, environmentDiffuseStrength,
        reflectionStrength, reflectionEnvironmentExposure, baseColorAlpha, alphaCutoff,
        normalScale, heightScale, terrainHeightBlendStrength,
        terrainMacroColor[0], terrainMacroColor[1], terrainMacroColor[2],
        heightMinSteps, heightMaxSteps, occlusionStrength, parallaxShadowStrength,
        textureLod.nearDistance, textureLod.farDistance, textureLod.mipBias, textureLod.alphaMipBias,
        terrainUvScale, lushTint[0], lushTint[1], lushTint[2], lushStrength,
        interiorRoomDepth, interiorLitShare, interiorLightBrightness, interiorDaylight, interiorBlur, interiorBlindShare, interiorFurniture, interiorTransmission}; };
    const auto captureUvSets=[&] { return std::array<int,6>{baseColorUvSet,
        metallicRoughnessUvSet, normalUvSet, occlusionUvSet, emissiveUvSet, heightUvSet}; };
    if(m_validationCached && (specularModel=="BlinnPhong" || specularModel=="MetallicRoughness") &&
        (alphaMode=="Opaque" || alphaMode=="Mask" || alphaMode=="Blend") &&
        captureFloats()==m_validatedFloats && captureUvSets()==m_validatedUvSets) return;
    if (specularModel != "BlinnPhong")
        specularModel = "MetallicRoughness";
    metallicFactor = std::clamp(metallicFactor, 0.f, 1.f);
    roughnessFactor = std::clamp(roughnessFactor, 0.045f, 1.f);
    subsurfaceWeight = std::clamp(subsurfaceWeight, 0.f, 1.f);
    subsurfaceRadius = glm::clamp(subsurfaceRadius, glm::vec3(0.f), glm::vec3(1.f));
    subsurfaceColor = glm::clamp(subsurfaceColor, glm::vec3(0.f), glm::vec3(1.f));
    subsurfaceThickness = std::clamp(subsurfaceThickness, 0.f, 1.f);
    subsurfaceTransmission = std::clamp(subsurfaceTransmission, 0.f, 1.f);
    environmentDiffuseStrength = std::clamp(environmentDiffuseStrength, 0.f, 4.f);
    reflectionStrength = std::clamp(reflectionStrength, 0.f, 4.f);
    interiorRoomDepth = std::clamp(interiorRoomDepth, 0.5f, 20.f);
    interiorLitShare = std::clamp(interiorLitShare, 0.f, 1.f);
    interiorLightBrightness = std::clamp(interiorLightBrightness, 0.f, 8.f);
    interiorDaylight = std::clamp(interiorDaylight, 0.f, 2.f);
    interiorBlur = std::clamp(interiorBlur, 0.f, 1.f);
    interiorBlindShare = std::clamp(interiorBlindShare, 0.f, 1.f);
    interiorFurniture = std::clamp(interiorFurniture, 0.f, 1.f);
    interiorTransmission = std::clamp(interiorTransmission, 0.f, 1.f);
    reflectionEnvironmentExposure = std::clamp(
        reflectionEnvironmentExposure, -16.f, 16.f);
    baseColorAlpha = std::clamp(baseColorAlpha, 0.f, 1.f);
    alphaCutoff = std::clamp(alphaCutoff, 0.f, 1.f);
    textureLod.Normalize();
    normalScale = std::max(normalScale, 0.f);
    heightScale = std::clamp(heightScale, 0.f, 0.2f);
    terrainHeightBlendStrength = std::clamp(terrainHeightBlendStrength, 0.f, 1.f);
    terrainMacroColor = glm::clamp(terrainMacroColor,
        glm::vec3(0.f), glm::vec3(1.f));
    terrainUvScale = std::clamp(terrainUvScale, 0.05f, 16.f);
    lushTint = glm::clamp(lushTint, glm::vec3(0.f), glm::vec3(4.f));
    lushStrength = std::clamp(lushStrength, 0.f, 1.f);
    heightMinSteps = std::clamp(heightMinSteps, 4.f, 64.f);
    heightMaxSteps = std::clamp(heightMaxSteps, heightMinSteps, 64.f);
    occlusionStrength = std::clamp(occlusionStrength, 0.f, 1.f);
    parallaxShadowStrength = std::clamp(parallaxShadowStrength, 0.f, 1.f);
    baseColorUvSet = std::clamp(baseColorUvSet, 0, 9);
    metallicRoughnessUvSet = std::clamp(metallicRoughnessUvSet, 0, 9);
    normalUvSet = std::clamp(normalUvSet, 0, 9);
    occlusionUvSet = std::clamp(occlusionUvSet, 0, 9);
    emissiveUvSet = std::clamp(emissiveUvSet, 0, 9);
    heightUvSet = std::clamp(heightUvSet, 0, 9);
    switch (GetAlphaMode())
    {
    case MaterialAlphaMode::Mask: alphaMode = "Mask"; break;
    case MaterialAlphaMode::Blend: alphaMode = "Blend"; break;
    default: alphaMode = "Opaque"; break;
    }
    m_validatedFloats=captureFloats();
    m_validatedUvSets=captureUvSets();
    m_validationCached=true;
}

uint32_t Material::PackTerrainLushTint(const Material* material)
{
    const glm::vec3 tint = material ? glm::clamp(material->lushTint, glm::vec3(0.f), glm::vec3(4.f))
        : glm::vec3(.72f, .92f, .55f);
    const float strength = material ? std::clamp(material->lushStrength, 0.f, 1.f) : 1.f;
    const glm::vec3 full = glm::mix(glm::vec3(1.f), tint, strength);
    // Channels over 1 (dark layers turning lighter) take a power-of-two scale.
    const float peak = std::max({full.r, full.g, full.b});
    const uint32_t exponent = peak > 2.f ? 2u : peak > 1.f ? 1u : 0u;
    const float scale = 1.f / float(1u << exponent);
    const auto byte = [scale](float value) { return uint32_t(std::lround(std::clamp(value * scale, 0.f, 1.f) * 255.f)) & 255u; };
    return byte(full.r) | (byte(full.g) << 8) | (byte(full.b) << 16) | (1u << 24) | (exponent << 25);
}

glm::vec3 Material::TerrainLushTint(const Material* material)
{
    const uint32_t packed = PackTerrainLushTint(material);
    return glm::vec3(float(packed & 255u), float((packed >> 8) & 255u), float((packed >> 16) & 255u)) / 255.f *
        float(1u << ((packed >> 25) & 3u));
}

Material::JsonValue Material::Serialize() const
{
    JsonValue value = Component::Serialize();
    value.Set("materialAsset", JsonValue(m_filePath));
    value.Set("shader", JsonValue(shader));
    value.Set("edgeColor", J4(edgeColor));
    value.Set("sphereTint", J4(sphereTint));
    value.Set("toonTint", J4(toonTint));
    value.Set("sphereTexture", JsonValue(TexturePath(sphereTexture)));
    value.Set("toonTexture", JsonValue(TexturePath(toonTexture)));
    value.Set("baseColorTexture", JsonValue(TexturePath(baseColorTexture)));
    value.Set("metallicRoughnessTexture", JsonValue(TexturePath(metallicRoughnessTexture)));
    value.Set("normalTexture", JsonValue(TexturePath(normalTexture)));
    value.Set("heightTexture", JsonValue(TexturePath(heightTexture)));
    value.Set("occlusionTexture", JsonValue(TexturePath(occlusionTexture)));
    value.Set("emissiveTexture", JsonValue(TexturePath(emissiveTexture)));
    value.Set("subsurfaceThicknessTexture",
        JsonValue(TexturePath(subsurfaceThicknessTexture)));
    value.Set("reflectionEnvironmentTexture", JsonValue(reflectionEnvironmentTexture));
    if (!lodMaterials.empty())
        value.Set("lodMaterials", Engine::Serialization::PrefabLod::WritePaths(lodMaterials));
    return value;
}

bool Material::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = Component::DrawProperties(ui);
    if (EditLodPathList(ui, "Prefab LOD materials", lodMaterials,
            Engine::Serialization::PrefabLod::MaximumLevels - 1,
            "Material asset per level; empty keeps this material"))
    {
        MarkConfigurationDirty();
        changed = true;
    }
    return changed;
}

Material* Material::GetLodMaterial(int lod)
{
    // The level an Impostor installed on this object (Mesh::PrepareAuthoredLods).
    if (lod > 0 && Owner)
        if (auto* impostor = Owner->GetComponent<Impostor>(); impostor && impostor->InstalledLevel() == lod)
            if (auto* material = impostor->LevelMaterial())
                return material;
    if (lod <= 0 || static_cast<size_t>(lod) > lodMaterials.size()) return this;
    const std::string& path = lodMaterials[static_cast<size_t>(lod) - 1];
    if (path.empty()) return this;
    if (m_lodMaterialInstances.size() < lodMaterials.size())
        m_lodMaterialInstances.resize(lodMaterials.size());
    auto& entry = m_lodMaterialInstances[static_cast<size_t>(lod) - 1];
    if (entry.path != path)
    {
        entry.path = path;
        entry.material.reset();
        auto material = std::make_unique<Material>();
        if (material->LoadFromFile(path))
        {
            material->Validate();
            entry.material = std::move(material);
        }
    }
    return entry.material ? entry.material.get() : this;
}

void Material::CopyResolvedStateFrom(const Material& source,
    const JsonValue* serializedSource)
{
    if (&source == this) return;
    m_lodMaterialInstances.clear();
    // Registered fields write through this component's bindings, never copy the
    // source's callbacks, Owner or lifecycle state. Serialized textures are not
    // registered fields; retain the exact resolved resources below instead of
    // reloading the material file and resolving ten texture paths per batch.
    if (serializedSource) Component::Deserialize(*serializedSource);
    else Component::Deserialize(source.Serialize());
    m_filePath = source.m_filePath;
    lodMaterials = source.lodMaterials;
    shader = source.shader;
    shaderError.clear();
    edgeColor = source.edgeColor;
    sphereTint = source.sphereTint;
    toonTint = source.toonTint;
    baseColorTexture = source.baseColorTexture;
    metallicRoughnessTexture = source.metallicRoughnessTexture;
    normalTexture = source.normalTexture;
    heightTexture = source.heightTexture;
    occlusionTexture = source.occlusionTexture;
    emissiveTexture = source.emissiveTexture;
    subsurfaceThicknessTexture = source.subsurfaceThicknessTexture;
    sphereTexture = source.sphereTexture;
    toonTexture = source.toonTexture;
    reflectionEnvironmentMap = source.reflectionEnvironmentMap;
    m_validationCached = false;
    m_texturesCached = false;
    m_preparedTextures = {};
    m_preparedTextureProvider = nullptr;
    Validate();
}

void Material::Deserialize(const JsonValue& value)
{
    if (value.Has("materialAsset") && !value["materialAsset"].AsString().empty())
        LoadFromFile(value["materialAsset"].AsString());
    Component::Deserialize(value);
    if (value.Has("shader") || value.Has("shaders")) shader = ReadSurfaceShader(value);
    shaderError.clear();
    if (!value.Has("specularModel") && value.Has("useMmdSpecular"))
        specularModel = (value["useMmdSpecular"].AsBool() ||
            value["useMmdSpecular"].AsString() == "true")
            ? "BlinnPhong" : "MetallicRoughness";
    edgeColor = from4(value["edgeColor"], edgeColor);
    sphereTint = from4(value["sphereTint"], sphereTint);
    toonTint = from4(value["toonTint"], toonTint);
    if (value.Has("lodMaterials"))
        lodMaterials = Engine::Serialization::PrefabLod::ReadPaths(value["lodMaterials"]);
    if (value.Has("baseColorTexture"))
        SetBaseColorTexture(value["baseColorTexture"].AsString());
    if (value.Has("sphereTexture"))
        SetSphereTexture(value["sphereTexture"].AsString());
    if (value.Has("toonTexture"))
        SetToonTexture(value["toonTexture"].AsString());
    if (value.Has("metallicRoughnessTexture"))
        SetMetallicRoughnessTexture(value["metallicRoughnessTexture"].AsString());
    if (value.Has("normalTexture"))
        SetNormalTexture(value["normalTexture"].AsString());
    if (value.Has("heightTexture"))
        SetHeightTexture(value["heightTexture"].AsString());
    if (value.Has("occlusionTexture"))
        SetOcclusionTexture(value["occlusionTexture"].AsString());
    if (value.Has("emissiveTexture"))
        SetEmissiveTexture(value["emissiveTexture"].AsString());
    if (value.Has("subsurfaceThicknessTexture"))
        SetSubsurfaceThicknessTexture(value["subsurfaceThicknessTexture"].AsString());
    if (value.Has("reflectionEnvironmentTexture"))
        SetReflectionEnvironmentTexture(value["reflectionEnvironmentTexture"].AsString());
    Validate();
}
}
