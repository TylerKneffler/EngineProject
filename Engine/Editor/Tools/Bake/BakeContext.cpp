#include "pch.h"
#include "Core/Platform/WinApi.h"
#include "Editor/Tools/Bake/BakeContext.h"

#include "Core/Components/Materials/Texture.h"
#include "Editor/Tools/AssetGeneratorRunner.h"
#include "Editor/Tools/ToolProcess.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <charconv>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>

namespace Engine::Editor::Bake
{
namespace fs = std::filesystem;
using Engine::Components::Mesh;
using Engine::Serialization::JsonValue;

namespace
{
constexpr uint32_t MeshMagic = 0x4853454d, MeshVersion = 7;
constexpr int TextureMaximum = 1024;

[[noreturn]] void Fail(const std::string& message) { throw std::runtime_error(message); }

// JSON with the shortest numbers that read back the same, so that rewriting a
// material changes only the lines whose values changed.
void AppendJson(const JsonValue& value, std::string& out, int indent)
{
    const std::string pad(size_t(indent + 1) * 2, ' '), end(size_t(indent) * 2, ' ');
    if (value.IsNumber())
    {
        char buffer[32];
        out.append(buffer, std::to_chars(buffer, buffer + sizeof(buffer), value.AsDouble()).ptr);
    }
    else if (value.IsArray() && value.ArraySize())
    {
        out += "[\n";
        for (size_t index = 0; index < value.ArraySize(); ++index)
        {
            out += pad;
            AppendJson(value.ArrayAt(index), out, indent + 1);
            out += index + 1 < value.ArraySize() ? ",\n" : "\n";
        }
        out += end + "]";
    }
    else if (value.IsObject() && value.ObjectSize())
    {
        out += "{\n";
        for (size_t index = 0; index < value.ObjectSize(); ++index)
        {
            out += pad + Engine::Serialization::JsonWriteCompact(JsonValue(value.ObjectKey(index))) + ": ";
            AppendJson(value.ObjectValue(index), out, indent + 1);
            out += index + 1 < value.ObjectSize() ? ",\n" : "\n";
        }
        out += end + "}";
    }
    else out += Engine::Serialization::JsonWriteCompact(value);
}

fs::path FindTextureCook()
{
    wchar_t self[MAX_PATH]{};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    const fs::path engine = AssetGeneratorRunner().EngineRoot();
    std::error_code ignored;
    for (const fs::path& folder : { fs::path(self).parent_path(), engine / "build" / "RelWithDebInfo", engine / "build" / "Release" })
        if (const fs::path file = folder / "TextureCook.exe"; fs::exists(file, ignored)) return file;
    Fail("TextureCook.exe is not built: build the target TextureCook in the engine.");
}

std::vector<double> ReadNumbers(const pugi::xml_node& node)
{
    std::string text = node.text().get();
    for (const auto item : node.children("item")) text += std::string(" ") + item.text().get();
    std::istringstream stream(text);
    std::vector<double> numbers;
    for (double number; stream >> number;) numbers.push_back(number);
    return numbers;
}

// As Transform composes it: T * Rz * Ry * Rx * S, angles in radians.
glm::dmat4 LocalMatrix(const pugi::xml_node& object)
{
    const auto transform = object.child("transform");
    const auto read = [&](const char* name, double fallback)
    {
        auto numbers = ReadNumbers(transform.child(name));
        numbers.resize(3, fallback);
        return glm::dvec3(numbers[0], numbers[1], numbers[2]);
    };
    const glm::dvec3 rotation = read("Transform.rotation", 0.);
    glm::dmat4 matrix = glm::translate(glm::dmat4(1.), read("Transform.position", 0.));
    matrix = glm::rotate(matrix, rotation.z, glm::dvec3(0., 0., 1.));
    matrix = glm::rotate(matrix, rotation.y, glm::dvec3(0., 1., 0.));
    matrix = glm::rotate(matrix, rotation.x, glm::dvec3(1., 0., 0.));
    return glm::scale(matrix, read("Transform.scale", 1.));
}

std::vector<std::string> ReadItems(const pugi::xml_node& list)
{
    std::vector<std::string> items;
    for (const auto item : list.children("item")) items.push_back(item.text().get());
    return items;
}

void WriteItems(pugi::xml_node owner, const char* name, std::vector<std::string>& items)
{
    while (!items.empty() && items.back().empty()) items.pop_back();
    owner.remove_child(name);
    if (items.empty()) return;
    auto list = owner.append_child(name);
    for (const auto& value : items)
    {
        auto item = list.append_child("item");
        if (value.empty()) item.append_attribute("_valueType") = "string";
        else item.text().set(value.c_str());
    }
}

void VisitObject(const pugi::xml_node& object, const glm::dmat4& toRoot, bool root, std::vector<PrefabPart>& parts)
{
    const auto components = object.child("components");
    PrefabPart part;
    part.mesh = components.child("components:Mesh");
    part.material = components.child("components:Material");
    part.baseMesh = part.mesh.attribute("Mesh.file").as_string();
    part.baseMaterial = part.material.attribute("Material.materialAsset").as_string();
    part.toRoot = toRoot;
    part.onRoot = root;
    if (!part.baseMesh.empty() && !part.baseMaterial.empty())
    {
        part.lodMeshes = ReadItems(part.mesh.child("Mesh.lodMeshes"));
        part.lodMaterials = ReadItems(part.material.child("Material.lodMaterials"));
        parts.push_back(std::move(part));
    }
    for (const auto child : object.child("children").children())
        if (child.attribute("enabled").as_bool(true)) VisitObject(child, toRoot * LocalMatrix(child), false, parts);
}
}

std::vector<glm::uvec3> MeshFile::Triangles() const
{
    std::vector<glm::uvec3> triangles((indices.empty() ? vertices.size() : indices.size()) / 3);
    for (size_t index = 0; index < triangles.size(); ++index)
        for (int corner = 0; corner < 3; ++corner)
            triangles[index][corner] = indices.empty() ? uint32_t(index * 3 + corner) : indices[index * 3 + corner];
    return triangles;
}

Context::Context(const std::atomic<bool>& cancelled, std::function<void(float, const std::string&)> report,
    std::function<void(const std::string&)> log)
    : m_cancelled(cancelled), m_report(std::move(report)), m_log(std::move(log)),
      m_temporary(fs::temp_directory_path() / ("engine_asset_bake_" + std::to_string(GetCurrentProcessId())))
{
    fs::create_directories(m_temporary);
}

Context::~Context()
{
    std::error_code ignored;
    fs::remove_all(m_temporary, ignored);
}

bool Context::Exists(const std::string& asset)
{
    std::error_code ignored;
    return !asset.empty() && fs::is_regular_file(Mesh::ResolveFilePath(asset), ignored);
}

fs::path Context::Find(const std::string& asset)
{
    if (!Exists(asset)) Fail("There is no file " + asset + ".");
    return Mesh::ResolveFilePath(asset);
}

MeshFile Context::ReadMesh(const fs::path& file)
{
    std::ifstream stream(file, std::ios::binary);
    uint32_t header[4]{};
    stream.read(reinterpret_cast<char*>(header), sizeof(header));
    std::error_code ignored;
    if (!stream || header[0] != MeshMagic || header[1] != MeshVersion ||
        fs::file_size(file, ignored) < sizeof(header) + uint64_t(header[2]) * sizeof(Mesh::Vertex) + uint64_t(header[3]) * 4)
        Fail(file.generic_string() + " is not a native .mesh file of version " + std::to_string(MeshVersion) + ".");
    MeshFile mesh;
    mesh.vertices.resize(header[2]);
    mesh.indices.resize(header[3]);
    stream.read(reinterpret_cast<char*>(mesh.vertices.data()), std::streamsize(mesh.vertices.size() * sizeof(Mesh::Vertex)));
    stream.read(reinterpret_cast<char*>(mesh.indices.data()), std::streamsize(mesh.indices.size() * 4));
    for (const uint32_t index : mesh.indices)
        if (index >= mesh.vertices.size()) Fail(file.generic_string() + " has an index past its vertices.");
    if (!stream) Fail("Could not read " + file.generic_string() + ".");
    return mesh;
}

void Context::WriteMesh(const fs::path& file, const MeshFile& mesh)
{
    fs::create_directories(file.parent_path());
    if (!Mesh::SaveNativeFile(file.string(), mesh.vertices, mesh.indices)) Fail("Could not write " + file.generic_string() + ".");
    m_written.push_back(file);
}

JsonValue Context::ReadMaterial(const std::string& asset)
{
    return Engine::Serialization::JsonParseFile(Find(asset).string());
}

void Context::WriteJson(const fs::path& file, const JsonValue& value)
{
    std::string text;
    AppendJson(value, text, 0);
    WriteText(file, text + "\n");
}

void Context::WriteText(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream stream(file, std::ios::binary | std::ios::trunc);
    stream << text;
    stream.close();
    if (!stream) Fail("Could not write " + file.generic_string() + ".");
    m_written.push_back(file);
}

void Context::RunTextureCook(const std::vector<std::wstring>& arguments)
{
    std::wstring line = QuoteToolArgument(FindTextureCook().wstring());
    for (const auto& argument : arguments) line += L" " + QuoteToolArgument(argument);
    std::string output, error;
    int exitCode = 1;
    const bool ran = RunToolProcess(line, m_temporary, m_cancelled, [&](const std::string& text) { output += "\n" + text; }, exitCode, error);
    Check();
    if (!ran || exitCode) Fail("TextureCook failed." + (ran ? output : " " + error));
}

void Context::CookTexture(const fs::path& png, const fs::path& file, const std::string& options)
{
    fs::create_directories(file.parent_path());
    std::vector<std::wstring> arguments;
    std::istringstream words(options);
    for (std::string word; words >> word;) arguments.emplace_back(word.begin(), word.end());
    arguments.push_back(png.wstring());
    arguments.push_back(fs::absolute(file).wstring());
    RunTextureCook(arguments);
    m_written.push_back(file);
}

std::shared_ptr<const Texture> Context::ReadTexture(const std::string& asset)
{
    if (asset.empty()) return nullptr;
    if (const auto known = m_textures.find(asset); known != m_textures.end()) return known->second;
    const fs::path file = Find(asset);
    auto texture = std::make_shared<Texture>();
    const auto store = [&](uint32_t width, uint32_t height, const uint8_t* rgba)
    {
        float linear[256];
        for (int value = 0; value < 256; ++value) linear[value] = SrgbToLinear(float(value) / 255.f);
        texture->rgba = Image(int(width), int(height), 4);
        for (size_t index = 0; index < texture->rgba.data.size(); ++index)
            texture->rgba.data[index] = index % 4 == 3 ? float(rgba[index]) / 255.f : linear[rgba[index]];
    };
    if (file.extension() == ".ktx2")
    {
        // Its own mip of that size: a cutout's keep their coverage.
        const fs::path raw = m_temporary / "texture.rgba";
        RunTextureCook({ L"--decode", fs::absolute(file).wstring(), raw.wstring(), std::to_wstring(TextureMaximum) });
        std::ifstream stream(raw, std::ios::binary);
        const std::string bytes{ std::istreambuf_iterator<char>(stream), {} };
        uint32_t size[2]{};
        if (bytes.size() >= 12) std::memcpy(size, bytes.data() + 4, 8);
        if (!size[0] || !size[1] || bytes.size() < 12 + uint64_t(size[0]) * size[1] * 4) Fail("Could not read " + asset + ".");
        store(size[0], size[1], reinterpret_cast<const uint8_t*>(bytes.data()) + 12);
    }
    else
    {
        const auto decoded = Engine::Components::Texture::DecodeDetached(file.string());
        if (!decoded || decoded->GetFormat() != Engine::Graphics::GraphicsTextureFormat::Rgba8 ||
            decoded->GetPixels().size() < size_t(decoded->GetWidth()) * decoded->GetHeight() * 4) Fail("Could not read " + asset + ".");
        store(decoded->GetWidth(), decoded->GetHeight(), decoded->GetPixels().data());
        int factor = 1;
        while (std::max(texture->rgba.width, texture->rgba.height) / factor > TextureMaximum) factor *= 2;
        if (factor > 1)
        {
            // Colour weighted by alpha: what a cutout hides must not bleed in.
            auto& data = texture->rgba.data;
            for (size_t index = 0; index < data.size(); ++index)
                if (index % 4 != 3) data[index] *= data[index - index % 4 + 3];
            texture->rgba = Downsample(texture->rgba, factor);
            for (size_t index = 0; index < data.size(); ++index)
                if (index % 4 != 3) data[index] /= std::max(data[index - index % 4 + 3], 1e-6f);
        }
    }
    return m_textures[asset] = std::move(texture);
}

Surface Context::MakeSurface(const MeshFile& mesh, const JsonValue& material)
{
    Surface surface;
    auto vertices = std::make_shared<SurfaceVertices>();
    const bool colored = material["useVertexColors"].AsBool();
    for (const auto& vertex : mesh.vertices)
    {
        vertices->positions.emplace_back(vertex.pos[0], vertex.pos[1], vertex.pos[2]);
        vertices->normals.emplace_back(vertex.normal[0], vertex.normal[1], vertex.normal[2]);
        vertices->uvs.emplace_back(vertex.uv[0], vertex.uv[1]);
        if (colored) vertices->colors.emplace_back(vertex.color[0], vertex.color[1], vertex.color[2]);
    }
    surface.vertices = std::move(vertices);
    surface.triangles = mesh.Triangles();
    surface.texture = ReadTexture(material["baseColorTexture"].AsString());
    // A .material file says baseColor, a Material component diffuse.
    const JsonValue& color = material.Has("baseColor") ? material["baseColor"] : material["diffuse"];
    if (color.ArraySize() >= 3)
        surface.baseColor = { color.ArrayAt(0).AsDouble(), color.ArrayAt(1).AsDouble(), color.ArrayAt(2).AsDouble() };
    if (material["alphaMode"].AsString() == "Mask")
        surface.alphaCutoff = material.Has("alphaCutoff") ? material["alphaCutoff"].AsDouble() : .5;
    surface.triplanarScale = std::max(material["triplanarScale"].AsDouble(), 0.);
    return surface;
}

Surface Placed(Surface surface, const glm::dmat4& matrix)
{
    if (matrix == glm::dmat4(1.)) return surface;
    auto vertices = std::make_shared<SurfaceVertices>(*surface.vertices);
    const glm::dmat3 normals = glm::transpose(glm::inverse(glm::dmat3(matrix)));
    for (auto& position : vertices->positions) position = glm::dvec3(matrix * glm::dvec4(position, 1.));
    for (auto& normal : vertices->normals)
    {
        normal = normals * normal;
        normal /= std::max(glm::length(normal), 1e-12);
    }
    surface.vertices = std::move(vertices);
    return surface;
}

std::string PrefabPart::MeshAt(int level) const
{
    return level == 0 ? baseMesh : size_t(level) <= lodMeshes.size() ? lodMeshes[size_t(level) - 1] : std::string();
}

std::string PrefabPart::MaterialAt(int level) const
{
    return level > 0 && size_t(level) <= lodMaterials.size() && !lodMaterials[size_t(level) - 1].empty()
        ? lodMaterials[size_t(level) - 1] : baseMaterial;
}

PrefabDocument::PrefabDocument(const fs::path& file) : m_file(file)
{
    const auto loaded = m_document.load_file(file.c_str(), pugi::parse_default | pugi::parse_declaration | pugi::parse_comments);
    if (!loaded || !Root()) Fail("Could not read the prefab " + file.generic_string() + (loaded ? "." : std::string(": ") + loaded.description()));
}

std::vector<PrefabPart> PrefabDocument::Parts() const
{
    std::vector<PrefabPart> parts;
    VisitObject(Root(), glm::dmat4(1.), true, parts);
    return parts;
}

void PrefabDocument::SaveLevels(Context& context, std::vector<PrefabPart>& parts)
{
    for (PrefabPart& part : parts)
    {
        WriteItems(part.mesh, "Mesh.lodMeshes", part.lodMeshes);
        WriteItems(part.material, "Material.lodMaterials", part.lodMaterials);
    }
    std::ostringstream text;
    m_document.save(text, "  ", pugi::format_default, pugi::encoding_utf8);
    context.WriteText(m_file, text.str());
}

std::vector<std::string> FindPrefabs(const std::vector<std::string>& sources)
{
    std::set<std::string> found;
    for (const std::string& source : sources)
    {
        const std::string asset = fs::path(source).lexically_normal().generic_string();
        bool known = false;
        if (fs::path(asset).extension() == ".prefab")
        {
            known = Context::Exists(asset);
            if (known) found.insert(asset);
        }
        else
        {
            std::vector<fs::path> folders{ asset };
            // The engine's folder of the same path adds to the project's.
            if (asset.rfind("Assets", 0) == 0)
                folders.push_back(AssetGeneratorRunner().AssetsRoot() / fs::path(asset).lexically_relative("Assets"));
            for (const auto& folder : folders)
            {
                std::error_code error;
                for (fs::directory_iterator entry(folder, error), end; !error && entry != end; entry.increment(error))
                {
                    known = true;
                    if (entry->path().extension() == ".prefab")
                        found.insert((fs::path(asset) / entry->path().filename()).lexically_normal().generic_string());
                }
            }
        }
        if (!known) Fail("There is no prefab or folder " + source + ".");
    }
    return { found.begin(), found.end() };
}
}
