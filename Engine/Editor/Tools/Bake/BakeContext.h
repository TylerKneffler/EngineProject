#pragma once

#include "Core/Components/Mesh/Mesh.h"
#include "Core/Serialization/Json.h"
#include "Editor/Tools/Bake/BakeImage.h"

#include <pugixml.hpp>

#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

// What a bake of assets works with: its progress, its messages and the files it
// reads and writes. Bakes run on AssetBake's thread; they throw a
// std::runtime_error with the reason when they cannot go on.
namespace Engine::Editor::Bake
{
struct Cancelled {};

// A native .mesh file. `indices` is empty when the file has none.
struct MeshFile
{
    std::vector<Engine::Components::Mesh::Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<glm::uvec3> Triangles() const;
};

class Context
{
public:
    Context(const std::atomic<bool>& cancelled, std::function<void(float, const std::string&)> report,
        std::function<void(const std::string&)> log);
    // Removes its folder of temporary images.
    ~Context();
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;

    // Throws Cancelled when the bake was cancelled; from any thread.
    void Check() const { if (m_cancelled) throw Cancelled{}; }
    void Report(float fraction, const std::string& stage) { m_report(fraction, stage); }
    void Log(const std::string& line) { m_log(line); }

    // The file an asset path names: the project's, else the engine's. Throws when there is none.
    static std::filesystem::path Find(const std::string& asset);
    static bool Exists(const std::string& asset);

    static MeshFile ReadMesh(const std::filesystem::path& file);
    void WriteMesh(const std::filesystem::path& file, const MeshFile& mesh);
    static Engine::Serialization::JsonValue ReadMaterial(const std::string& asset);
    void WriteJson(const std::filesystem::path& file, const Engine::Serialization::JsonValue& value);
    void WriteText(const std::filesystem::path& file, const std::string& text);
    // A PNG cooked to KTX2 by TextureCook with these options.
    void CookTexture(const std::filesystem::path& png, const std::filesystem::path& file, const std::string& options);
    // A material's colour texture, linear, at most 1024 pixels a side; null for an empty path.
    std::shared_ptr<const Texture> ReadTexture(const std::string& asset);
    // A mesh drawn with a material's base colour, texture and cutout.
    Surface MakeSurface(const MeshFile& mesh, const Engine::Serialization::JsonValue& material);

    // For images on their way to TextureCook.
    const std::filesystem::path& TemporaryFolder() const { return m_temporary; }
    const std::vector<std::filesystem::path>& Written() const { return m_written; }

private:
    void RunTextureCook(const std::vector<std::wstring>& arguments);

    const std::atomic<bool>& m_cancelled;
    std::function<void(float, const std::string&)> m_report;
    std::function<void(const std::string&)> m_log;
    std::filesystem::path m_temporary;
    std::vector<std::filesystem::path> m_written;
    std::map<std::string, std::shared_ptr<const Texture>> m_textures;
};

// The surface moved by a matrix.
Surface Placed(Surface surface, const glm::dmat4& matrix);

// A Mesh and a Material of one object in a prefab file, with their levels
// (Mesh.lodMeshes, Material.lodMaterials; level 0 is the object's own).
struct PrefabPart
{
    pugi::xml_node mesh, material;
    std::string baseMesh, baseMaterial;
    std::vector<std::string> lodMeshes, lodMaterials;
    glm::dmat4 toRoot{ 1. };
    bool onRoot = false;

    std::string MeshAt(int level) const;
    std::string MaterialAt(int level) const;
};

class PrefabDocument
{
public:
    explicit PrefabDocument(const std::filesystem::path& file);
    pugi::xml_node Root() const { return m_document.document_element().child("object"); }
    // Those of the root and of its enabled children.
    std::vector<PrefabPart> Parts() const;
    // The parts' levels back into the document, and the file written.
    void SaveLevels(Context& context, std::vector<PrefabPart>& parts);

private:
    std::filesystem::path m_file;
    pugi::xml_document m_document;
};

// The prefabs in these folders and files ("Assets/..."), the project's before
// the engine's of the same path; as asset paths, sorted. Throws for one that is neither.
std::vector<std::string> FindPrefabs(const std::vector<std::string>& sources);
}
