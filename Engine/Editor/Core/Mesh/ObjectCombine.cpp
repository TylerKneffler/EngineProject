#include "pch.h"
#include "Engine/Editor/Core/Mesh/ObjectCombine.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Animation/SkinnedMesh.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Physics/PrimitiveObjectCollider.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/Json.h"

#include <glm/gtc/matrix_transform.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/quaternion.hpp>

#include <array>
#include <cctype>
#include <deque>
#include <set>
#include <cstdio>
#include <functional>
#include <limits>
#include <map>
#include <memory>

namespace Engine::Editor
{
namespace
{
using Engine::Components::Material;
using Engine::Components::Mesh;
namespace fs = std::filesystem;

struct Part
{
    Mesh* mesh = nullptr;
    glm::mat4 world{1.f};
    const Material* material = nullptr;
    size_t materialKey = 0;
    std::vector<std::string> lods;   // Mesh.lodMeshes ("" hides the part there)
};

// Why a mesh cannot be combined (empty: it can).
std::string Unsupported(const Mesh& mesh)
{
    if (mesh.IsInstanced()) return "instanced";
    if (mesh.HasMorphTargets()) return "morph targets";
    if (mesh.Owner && mesh.Owner->GetComponent<Engine::Components::SkinnedMesh>()) return "skinned";
    if (mesh.GetVertices().empty()) return "no vertices";
    return {};
}

// The selection without objects whose ancestor is also selected.
std::vector<Engine::Core::Object*> Roots(const std::vector<Engine::Core::Object*>& selection)
{
    std::vector<Engine::Core::Object*> roots;
    for (auto* object : selection)
    {
        bool covered = false;
        for (auto* parent = object ? object->Parent : nullptr; parent; parent = parent->Parent)
            if (std::find(selection.begin(), selection.end(), parent) != selection.end()) { covered = true; break; }
        if (object && !covered) roots.push_back(object);
    }
    return roots;
}

void Collect(Engine::Core::Object* object, std::vector<Part>& parts, size_t& skipped)
{
    if (!object || object->runtimeOnly || !object->IsEnabledInHierarchy()) return;
    if (auto* mesh = object->GetComponent<Mesh>())
    {
        if (!Unsupported(*mesh).empty()) ++skipped;
        else
        {
            Part part;
            part.mesh = mesh;
            part.world = object->transform.GetWorldMatrix();
            part.material = object->GetComponent<Material>();
            // Parts of one material state share a result mesh.
            part.materialKey = part.material ? std::hash<std::string>{}(part.material->GetFilePath() + "|" +
                Engine::Serialization::JsonWriteCompact(part.material->Serialize())) : 0;
            part.lods = mesh->lodMeshes;
            parts.push_back(std::move(part));
        }
    }
    for (auto* child : object->Children) Collect(child, parts, skipped);
}

size_t Triangles(const Mesh& mesh)
{
    return (mesh.GetIndices().empty() ? mesh.GetVertices().size() : mesh.GetIndices().size()) / 3;
}

// Position, rotation (radians) and per-axis scale of a matrix, for an object's transform.
void SetTransform(Engine::Core::Object& object, const glm::mat4& matrix)
{
    glm::mat3 rotation(matrix);
    glm::vec3 scale(1.f);
    for (int axis = 0; axis < 3; ++axis)
    {
        scale[axis] = std::max(glm::length(rotation[axis]), 1.e-6f);
        rotation[axis] /= scale[axis];
    }
    if (glm::determinant(rotation) < 0.f) { scale.x = -scale.x; rotation[0] = -rotation[0]; }
    object.transform.position = glm::vec3(matrix[3]);
    object.transform.rotation = glm::eulerAngles(glm::quat_cast(rotation));
    object.transform.scale = scale;
}

std::string Sanitized(std::string text)
{
    for (char& c : text)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_')) c = '_';
    return text.empty() ? std::string("Combined") : text;
}
}

ObjectCombinePreview PreviewObjectCombine(const std::vector<Engine::Core::Object*>& selection)
{
    ObjectCombinePreview preview;
    const auto roots = Roots(selection);
    preview.objects = roots.size();
    std::vector<Part> parts;
    for (auto* root : roots) Collect(root, parts, preview.skipped);
    preview.parts = parts.size();
    std::vector<size_t> materials;
    for (const Part& part : parts)
    {
        preview.triangles += Triangles(*part.mesh);
        preview.vertices += part.mesh->GetVertices().size();
        preview.levels = std::max(preview.levels, 1 + part.lods.size());
        if (std::find(materials.begin(), materials.end(), part.materialKey) == materials.end())
            materials.push_back(part.materialKey);
    }
    preview.materials = materials.size();
    std::set<std::string> mergeKeys;
    for (const Part& part : parts) mergeKeys.insert(part.material ? MaterialMergeKey(*part.material) : std::string());
    preview.mergedMaterials = mergeKeys.size();
    if (roots.empty()) preview.problem = "Select the objects to combine in the Hierarchy.";
    else if (parts.size() < 2) preview.problem = "The selection has fewer than two meshes to combine.";
    return preview;
}

Engine::Core::Object* CombineObjects(Engine::Scene::Scene& scene,
    const std::vector<Engine::Core::Object*>& selection, const ObjectCombineSettings& settings,
    const std::filesystem::path& folderPath, const std::filesystem::path& assetsRoot, std::string& report)
{
    const ObjectCombinePreview preview = PreviewObjectCombine(selection);
    if (!preview.problem.empty()) { report = preview.problem; return nullptr; }
    const auto roots = Roots(selection);
    std::vector<Part> parts;
    size_t skipped = 0;
    for (auto* root : roots) Collect(root, parts, skipped);

    // The result's frame.
    glm::mat4 pivot(1.f);
    if (settings.pivot == ObjectCombineSettings::Pivot::FirstSelected)
    {
        glm::mat4 world = roots.front()->transform.GetWorldMatrix();
        for (int axis = 0; axis < 3; ++axis) world[axis] = glm::normalize(world[axis]);   // without scale
        pivot = world;
    }
    else if (settings.pivot == ObjectCombineSettings::Pivot::BoundsBottom)
    {
        glm::vec3 low(std::numeric_limits<float>::max()), high(-std::numeric_limits<float>::max());
        for (const Part& part : parts)
            for (const auto& vertex : part.mesh->GetVertices())
            {
                const glm::vec3 p = glm::vec3(part.world * glm::vec4(vertex.pos[0], vertex.pos[1], vertex.pos[2], 1.f));
                low = glm::min(low, p);
                high = glm::max(high, p);
            }
        pivot = glm::translate(glm::mat4(1.f), glm::vec3((low.x + high.x) * .5f, low.y, (low.z + high.z) * .5f));
    }
    const glm::mat4 toPivot = glm::inverse(pivot);

    // The meshes' folder, inside the assets folder (their "Assets/" paths).
    std::error_code error;
    const fs::path assets = fs::weakly_canonical(assetsRoot, error);
    fs::create_directories(folderPath, error);
    const fs::path folder = fs::weakly_canonical(folderPath, error);
    const fs::path relativeFolder = folder.lexically_relative(assets);
    if (error || relativeFolder.empty() || *relativeFolder.begin() == "..")
    { report = "The meshes' folder is not inside the assets folder: " + folder.string(); return nullptr; }
    const std::string name = Sanitized(settings.name.empty() ? roots.front()->name : settings.name);
    // A new file name (an earlier combine's meshes are never overwritten).
    const auto newFile = [&](const std::string& stem) {
        fs::path path = folder / (stem + ".mesh");
        for (int copy = 2; fs::exists(path); ++copy) path = folder / (stem + "_" + std::to_string(copy) + ".mesh");
        return path;
    };
    const auto portable = [&](const fs::path& path) {
        return "Assets/" + fs::weakly_canonical(path, error).lexically_relative(assets).generic_string();
    };

    // The parts' level geometry: their own at 0, their lodMeshes files above.
    std::map<std::string, std::unique_ptr<Mesh>> levelFiles;
    const auto levelMesh = [&](const Part& part, size_t level) -> const Mesh* {
        if (level == 0 || part.lods.empty()) return part.mesh;
        const std::string& file = part.lods[std::min(level, part.lods.size()) - 1];
        if (file.empty()) return nullptr;   // hidden at this level
        auto& loaded = levelFiles[file];
        if (!loaded)
        {
            loaded = std::make_unique<Mesh>();
            try { loaded->LoadFromFile(file); }
            catch (const std::exception&) { loaded = std::make_unique<Mesh>(); }   // unreadable: the base mesh
        }
        return loaded->GetVertices().empty() ? part.mesh : loaded.get();
    };
    size_t levels = 1;
    if (settings.combineLods)
        for (const Part& part : parts) levels = std::max(levels, 1 + part.lods.size());

    // Merge materials: parts whose materials differ only in colours and the
    // mergeable textures share one (MaterialMerge.h); their vertices change
    // on copies (colours folded, uvs into their atlas cells).
    size_t written = 0;
    std::map<size_t, MaterialMergeResult> mergedGroups;   // by the parts' new material key
    std::map<const Part*, MaterialMergeResult::Remap> remaps;
    size_t mergedFrom = 0;
    if (settings.mergeMaterials)
    {
        std::map<std::string, std::vector<size_t>> groups;   // merge key -> material keys, in order
        std::map<size_t, const Material*> materialOf;
        for (const Part& part : parts)
        {
            if (!part.material) continue;
            auto& keys = groups[MaterialMergeKey(*part.material)];
            if (std::find(keys.begin(), keys.end(), part.materialKey) == keys.end()) keys.push_back(part.materialKey);
            materialOf[part.materialKey] = part.material;
        }
        size_t index = 0;
        for (const auto& [mergeKey, keys] : groups)
        {
            if (keys.size() < 2) continue;
            std::vector<MaterialMergeMember> members;
            for (const size_t key : keys)
            {
                MaterialMergeMember member;
                member.material = materialOf[key];
                for (const Part& part : parts)
                    if (part.materialKey == key)
                        for (size_t level = 0; level < levels; ++level)
                            if (const Mesh* mesh = levelMesh(part, level)) member.vertices.push_back(&mesh->GetVertices());
                members.push_back(std::move(member));
            }
            std::string stem = name + "_materials" + (index ? std::to_string(index + 1) : std::string());
            for (int copy = 2; fs::exists(folder / (stem + "_baseColor.png")); ++copy)
                stem = name + "_materials" + std::to_string(index + 1) + "_" + std::to_string(copy);
            ++index;
            MaterialMergeResult result = MergeMaterials(members, settings.atlas, folder, stem);
            if (!result.merged) continue;   // left as separate materials
            const size_t groupKey = std::hash<std::string>{}(mergeKey) ^ 0x9e3779b97f4a7c15ull;
            for (Part& part : parts)
                for (size_t member = 0; member < keys.size(); ++member)
                    if (part.materialKey == keys[member])
                    {
                        remaps[&part] = result.remaps[member];
                        part.materialKey = groupKey;
                        break;
                    }
            for (const auto& texture : result.textures) written += texture.empty() ? 0 : 1;
            mergedFrom += keys.size();
            mergedGroups[groupKey] = std::move(result);
        }
    }
    std::deque<std::vector<Engine::Components::Mesh::Vertex>> remapped;   // copies the inputs point at

    // One result mesh per material, each level combined.
    std::vector<size_t> materialOrder;
    for (const Part& part : parts)
        if (std::find(materialOrder.begin(), materialOrder.end(), part.materialKey) == materialOrder.end())
            materialOrder.push_back(part.materialKey);
    struct Output { const Part* first = nullptr; std::vector<std::string> files; size_t triangles = 0, vertices = 0; };
    std::vector<Output> outputs;
    size_t hidden = 0, welded = 0, sourceTriangles = 0, sourceVertices = 0;
    for (size_t group = 0; group < materialOrder.size(); ++group)
    {
        Output output;
        std::string materialName;
        for (const Part& part : parts)
            if (part.materialKey == materialOrder[group])
            {
                if (!output.first) output.first = &part;
                sourceTriangles += Triangles(*part.mesh);
                sourceVertices += part.mesh->GetVertices().size();
            }
        if (mergedGroups.count(materialOrder[group])) materialName = "merged";
        else if (output.first->material && !output.first->material->GetFilePath().empty())
            materialName = fs::path(output.first->material->GetFilePath()).stem().string();
        else materialName = "material" + std::to_string(group + 1);
        const std::string stem = materialOrder.size() > 1 ? name + "_" + Sanitized(materialName) : name;
        MeshCombineResult previous;
        for (size_t level = 0; level < levels; ++level)
        {
            std::vector<MeshCombinePart> inputs;
            for (const Part& part : parts)
            {
                if (part.materialKey != materialOrder[group]) continue;
                if (const Mesh* mesh = levelMesh(part, level))
                {
                    const auto* vertexList = &mesh->GetVertices();
                    if (const auto remap = remaps.find(&part); remap != remaps.end())
                    {
                        remapped.push_back(mesh->GetVertices());
                        ApplyMaterialRemap(remap->second, remapped.back());
                        vertexList = &remapped.back();
                    }
                    inputs.push_back({vertexList, &mesh->GetIndices(), toPivot * part.world});
                }
            }
            MeshCombineResult result = CombineMeshParts(inputs, settings.geometry);
            if (level == 0)
            {
                hidden += result.hiddenTriangles;
                welded += result.weldedVertices;
                output.triangles = result.indices.size() / 3;
                output.vertices = result.vertices.size();
            }
            if (result.indices.empty()) { output.files.push_back({}); previous = std::move(result); continue; }
            if (level > 0 && result.indices == previous.indices && result.vertices.size() == previous.vertices.size())
            { output.files.push_back(output.files.back()); continue; }   // this level changed nothing here
            const fs::path file = newFile(level == 0 ? stem : stem + "_lod" + std::to_string(level));
            if (!Mesh::SaveNativeFile(file.string(), result.vertices, result.indices))
            { report = "Cannot write " + file.string(); return nullptr; }
            ++written;
            output.files.push_back(portable(file));
            previous = std::move(result);
        }
        if (output.files.front().empty()) continue;   // every face of this material was hidden
        outputs.push_back(std::move(output));
    }
    if (outputs.empty()) { report = "Nothing was left to combine."; return nullptr; }

    // The result: one object, or a group of one per material.
    auto* provider = scene.GetGraphicsProvider();
    Engine::Core::Object* root = scene.AddObject("Combined " + name);
    SetTransform(*root, pivot);
    for (const Output& output : outputs)
    {
        Engine::Core::Object* holder = root;
        if (outputs.size() > 1)
        {
            holder = scene.AddObject(mergedGroups.count(output.first->materialKey) ? std::string("Merged materials")
                : output.first->material && !output.first->material->GetFilePath().empty()
                ? fs::path(output.first->material->GetFilePath()).stem().string() : std::string("Material"));
            scene.SetParentLocal(holder, root);
        }
        auto* mesh = holder->AddComponent<Mesh>();
        mesh->LoadFromFile(output.files.front());
        if (output.files.size() > 1)
        {
            // The parts' level distances (the first part that has levels).
            const Mesh* settingsFrom = output.first->mesh;
            for (const Part& part : parts)
                if (!part.lods.empty()) { settingsFrom = part.mesh; break; }
            mesh->lodMeshes.assign(output.files.begin() + 1, output.files.end());
            mesh->gpuLodSelection = settingsFrom->gpuLodSelection || !settingsFrom->lodMeshes.empty();
            mesh->gpuLod1Distance = settingsFrom->gpuLod1Distance;
            mesh->gpuLod2Distance = settingsFrom->gpuLod2Distance;
        }
        mesh->OnAfterDeserialize(provider);
        if (output.first->material)
        {
            auto* material = holder->AddComponent<Material>();
            material->CopyResolvedStateFrom(*output.first->material);
            if (const auto mergedGroup = mergedGroups.find(output.first->materialKey); mergedGroup != mergedGroups.end())
            {
                std::array<std::string, 5> textures;
                for (size_t slot = 0; slot < textures.size(); ++slot)
                    if (!mergedGroup->second.textures[slot].empty()) textures[slot] = portable(mergedGroup->second.textures[slot]);
                ApplyMergedMaterial(*material, mergedGroup->second, textures);
            }
            material->OnAfterDeserialize(provider);
        }
        else holder->AddComponent<Material>();
    }
    // Colliders: copies under the result, where they were.
    size_t colliders = 0;
    if (settings.keepColliders)
    {
        std::function<void(Engine::Core::Object*)> copyColliders = [&](Engine::Core::Object* object) {
            if (!object || object->runtimeOnly || !object->IsEnabledInHierarchy()) return;
            if (auto* collider = object->GetComponent<Engine::Components::PrimitiveObjectCollider>())
            {
                auto* copy = scene.AddObject(object->name + " collider");
                scene.SetParentLocal(copy, root);
                SetTransform(*copy, toPivot * object->transform.GetWorldMatrix());
                copy->AddComponent<Engine::Components::PrimitiveObjectCollider>()->Deserialize(collider->Serialize());
                if (auto* body = object->GetComponent<Engine::Components::RigidBody>())
                    copy->AddComponent<Engine::Components::RigidBody>()->Deserialize(body->Serialize());
                ++colliders;
            }
            for (auto* child : object->Children) copyColliders(child);
        };
        for (auto* original : roots) copyColliders(original);
    }

    // The originals: disabled, or deleted (objects inside a prefab instance
    // are only disabled: deleting them is not an override).
    size_t disabled = 0, deleted = 0;
    for (auto* original : roots)
    {
        auto* prefabRoot = original->GetPrefabInstanceRoot();
        if (settings.originals == ObjectCombineSettings::Originals::Delete && (!prefabRoot || prefabRoot == original))
        { scene.RemoveObject(original); ++deleted; }
        else if (original->enabled) { original->Disabled(); original->InvalidatePrefabOverrideCache(); ++disabled; }
    }

    size_t triangles = 0, vertices = 0;
    for (const Output& output : outputs) { triangles += output.triangles; vertices += output.vertices; }
    char buffer[640];
    std::snprintf(buffer, sizeof(buffer),
        "Combined %zu meshes into %zu (one per material, %zu level%s): triangles %zu -> %zu "
        "(%zu hidden faces removed), vertices %zu -> %zu (%zu welded); %zu file%s in %s; "
        "%zu collider%s copied; originals %s%s.",
        parts.size(), outputs.size(), levels, levels == 1 ? "" : "s", sourceTriangles, triangles, hidden,
        sourceVertices, vertices, welded, written, written == 1 ? "" : "s",
        folder.lexically_relative(assets).generic_string().c_str(), colliders, colliders == 1 ? "" : "s",
        deleted ? "deleted" : "disabled",
        skipped ? (" (" + std::to_string(skipped) + " unsupported meshes left as they were)").c_str() : "");
    report = buffer;
    if (mergedFrom)
    {
        report += " Merged " + std::to_string(mergedFrom) + " materials into " + std::to_string(mergedGroups.size());
        for (const auto& [key, group] : mergedGroups)
            if (group.atlasWidth)
            { report += " (atlas " + std::to_string(group.atlasWidth) + "x" + std::to_string(group.atlasHeight) + ")"; break; }
        report += ".";
    }
    return root;
}

ObjectBooleanPreview PreviewObjectBoolean(const std::vector<Engine::Core::Object*>& selection)
{
    ObjectBooleanPreview preview;
    const auto roots = Roots(selection);
    preview.objects = roots.size();
    if (!roots.empty()) preview.target = roots.front()->name;
    size_t withMeshes = 0;
    for (auto* root : roots)
    {
        std::vector<Part> parts;
        Collect(root, parts, preview.skipped);
        if (!parts.empty()) ++withMeshes;
        preview.parts += parts.size();
        for (const Part& part : parts) preview.triangles += Triangles(*part.mesh);
    }
    if (roots.size() < 2) preview.problem = "Select the target, then the cutters, in the Hierarchy.";
    else if (withMeshes < roots.size()) preview.problem = "Every selected object needs a mesh (its own or its children's).";
    return preview;
}

Engine::Core::Object* BooleanObjects(Engine::Scene::Scene& scene,
    const std::vector<Engine::Core::Object*>& selection, const ObjectBooleanSettings& settings,
    const std::filesystem::path& folderPath, const std::filesystem::path& assetsRoot, std::string& report)
{
    const ObjectBooleanPreview preview = PreviewObjectBoolean(selection);
    if (!preview.problem.empty()) { report = preview.problem; return nullptr; }
    const auto roots = Roots(selection);
    std::vector<Part> parts;
    std::vector<size_t> operandOf;
    std::vector<std::string> names;
    size_t skipped = 0;
    bool hadLods = false;
    for (size_t operand = 0; operand < roots.size(); ++operand)
    {
        Collect(roots[operand], parts, skipped);
        operandOf.resize(parts.size(), operand);
        names.push_back(roots[operand]->name);
    }
    for (const Part& part : parts) hadLods = hadLods || !part.lods.empty();

    // The result's frame: the target's, without its scale.
    glm::mat4 pivot = roots.front()->transform.GetWorldMatrix();
    for (int axis = 0; axis < 3; ++axis) pivot[axis] = glm::normalize(pivot[axis]);
    const glm::mat4 toPivot = glm::inverse(pivot);

    std::vector<size_t> materialKeys;   // output material index -> part material key
    std::vector<MeshBooleanPart> inputs;
    for (size_t index = 0; index < parts.size(); ++index)
    {
        const Part& part = parts[index];
        auto found = std::find(materialKeys.begin(), materialKeys.end(), part.materialKey);
        if (found == materialKeys.end()) found = materialKeys.insert(materialKeys.end(), part.materialKey);
        MeshBooleanPart input;
        input.vertices = &part.mesh->GetVertices();
        input.indices = &part.mesh->GetIndices();
        input.transform = toPivot * part.world;
        input.operand = operandOf[index];
        input.material = static_cast<uint32_t>(found - materialKeys.begin());
        inputs.push_back(input);
    }
    const MeshBooleanResult result = BooleanMeshParts(inputs, settings.operation, names, settings.geometry);
    if (!result.ok) { report = result.error; return nullptr; }

    std::error_code error;
    const fs::path assets = fs::weakly_canonical(assetsRoot, error);
    fs::create_directories(folderPath, error);
    const fs::path folder = fs::weakly_canonical(folderPath, error);
    const fs::path relativeFolder = folder.lexically_relative(assets);
    if (error || relativeFolder.empty() || *relativeFolder.begin() == "..")
    { report = "The meshes' folder is not inside the assets folder: " + folder.string(); return nullptr; }
    const std::string name = Sanitized(settings.name.empty() ? roots.front()->name : settings.name);
    const auto portable = [&](const fs::path& path) {
        return "Assets/" + fs::weakly_canonical(path, error).lexically_relative(assets).generic_string();
    };
    const auto materialOf = [&](uint32_t material) -> const Material* {
        for (const Part& part : parts)
            if (part.materialKey == materialKeys[material]) return part.material;
        return nullptr;
    };

    auto* provider = scene.GetGraphicsProvider();
    std::vector<std::pair<std::string, uint32_t>> files;   // file, material
    for (size_t index = 0; index < result.outputs.size(); ++index)
    {
        const auto& output = result.outputs[index];
        const Material* material = materialOf(output.material);
        std::string stem = name;
        if (result.outputs.size() > 1)
            stem += "_" + Sanitized(material && !material->GetFilePath().empty()
                ? fs::path(material->GetFilePath()).stem().string() : "material" + std::to_string(index + 1));
        fs::path file = folder / (stem + ".mesh");
        for (int copy = 2; fs::exists(file); ++copy) file = folder / (stem + "_" + std::to_string(copy) + ".mesh");
        if (!Mesh::SaveNativeFile(file.string(), output.vertices, output.indices))
        { report = "Cannot write " + file.string(); return nullptr; }
        files.emplace_back(portable(file), output.material);
    }

    Engine::Core::Object* root = scene.AddObject("Boolean " + name);
    SetTransform(*root, pivot);
    for (const auto& [file, materialIndex] : files)
    {
        const Material* source = materialOf(materialIndex);
        Engine::Core::Object* holder = root;
        if (files.size() > 1)
        {
            holder = scene.AddObject(source && !source->GetFilePath().empty()
                ? fs::path(source->GetFilePath()).stem().string() : std::string("Material"));
            scene.SetParentLocal(holder, root);
        }
        auto* mesh = holder->AddComponent<Mesh>();
        mesh->LoadFromFile(file);
        mesh->OnAfterDeserialize(provider);
        auto* material = holder->AddComponent<Material>();
        if (source) { material->CopyResolvedStateFrom(*source); material->OnAfterDeserialize(provider); }
    }

    size_t deleted = 0;
    for (auto* original : roots)
    {
        auto* prefabRoot = original->GetPrefabInstanceRoot();
        if (settings.originals == ObjectCombineSettings::Originals::Delete && (!prefabRoot || prefabRoot == original))
        { scene.RemoveObject(original); ++deleted; }
        else if (original->enabled) { original->Disabled(); original->InvalidatePrefabOverrideCache(); }
    }

    static const char* operations[]{ "Union of", "Difference of", "Intersection of" };
    char buffer[512];
    std::snprintf(buffer, sizeof(buffer),
        "%s %zu objects (%zu meshes): triangles %zu -> %zu, %zu vertices; %zu file%s in %s; originals %s.",
        operations[static_cast<int>(settings.operation)], roots.size(), parts.size(), result.sourceTriangles,
        result.triangles, result.vertices, files.size(), files.size() == 1 ? "" : "s",
        relativeFolder.generic_string().c_str(), deleted ? "deleted" : "disabled");
    report = buffer;
    if (skipped) report += " " + std::to_string(skipped) + " unsupported meshes were left out.";
    if (hadLods) report += " LOD levels were not carried over.";
    return root;
}
}
