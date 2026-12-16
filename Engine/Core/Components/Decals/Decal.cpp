#include "Core/Components/Decals/Decal.h"
#include "Core/Components/Animation/SkinnedMesh.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Terrain.h"
#include "Core/Components/Terrain/Volume/VolumeTerrain.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cfloat>
#include <cmath>
#include <limits>
#include <cstdio>
#include <glm/gtc/constants.hpp>

namespace Engine::Components
{
namespace
{
constexpr size_t MaximumTriangles = 200000;
constexpr int MaximumTerrainSamples = 256;   // per side

void Hash(uint64_t& hash, const void* bytes, size_t count)
{
    const auto* data = static_cast<const unsigned char*>(bytes);
    for (size_t i = 0; i < count; ++i) { hash ^= data[i]; hash *= 1099511628211ull; }
}

bool Finite(const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

struct Box { glm::vec3 minimum{FLT_MAX}, maximum{-FLT_MAX}; };

// The world (or any space's) box around a transformed local box.
Box TransformBox(const glm::vec3& minimum, const glm::vec3& maximum, const glm::mat4& matrix)
{
    Box box;
    for (int corner = 0; corner < 8; ++corner)
    {
        const glm::vec3 local((corner & 1) ? maximum.x : minimum.x,
            (corner & 2) ? maximum.y : minimum.y, (corner & 4) ? maximum.z : minimum.z);
        const glm::vec3 p(matrix * glm::vec4(local, 1.f));
        box.minimum = glm::min(box.minimum, p);
        box.maximum = glm::max(box.maximum, p);
    }
    return box;
}

bool Overlaps(const glm::vec3& aMin, const glm::vec3& aMax, const glm::vec3& bMin, const glm::vec3& bMax)
{
    return aMin.x <= bMax.x && aMax.x >= bMin.x && aMin.y <= bMax.y && aMax.y >= bMin.y &&
        aMin.z <= bMax.z && aMax.z >= bMin.z;
}

double Seconds()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

glm::vec3 Unit(const glm::vec3& v, const glm::vec3& fallback)
{
    const float length = glm::length(v);
    return length > 1e-12f ? v / length : fallback;
}
}

Decal::Decal()
{
    SetTypeName(COMPONENT_TYPE_NAME(Decal));
    singlecomponent = true;
    RegisterField("image", image); RegisterField("tint", tint);
    RegisterField("opacity", opacity); RegisterField("roughness", roughness);
    RegisterField("width", width); RegisterField("height", height); RegisterField("depth", depth);
    RegisterField("surfaceOffset", surfaceOffset); RegisterField("maximumAngle", maximumAngle);
    RegisterField("projectOnObjects", projectOnObjects); RegisterField("projectOnTerrain", projectOnTerrain);
    RegisterField("targetObjectName", targetObjectName); RegisterField("terrainSpacing", terrainSpacing);
}

size_t Decal::BuildFromTriangles(const std::vector<Triangle>& triangles, const glm::mat4& world,
    std::vector<Mesh::Vertex>& vertices) const
{
    vertices.clear();
    if (!(width > 0.f) || !(height > 0.f) || !(depth > 0.f) || std::abs(glm::determinant(world)) < 1e-12f)
        return 0;
    const glm::mat4 toLocal = glm::inverse(world);
    const glm::mat3 normalToLocal = glm::transpose(glm::mat3(world));
    const glm::vec3 forward = Unit(glm::vec3(world[2]), {0.f, 0.f, 1.f});
    const glm::vec3 right = Unit(glm::vec3(world[0]), {1.f, 0.f, 0.f});
    const float minimumFacing = std::cos(glm::radians(std::clamp(maximumAngle, 0.f, 89.9f)));
    const glm::vec3 half(width * .5f, height * .5f, depth * .5f);
    std::vector<glm::vec3> polygon, clipped;
    size_t count = 0;
    for (const Triangle& triangle : triangles)
    {
        if (count >= MaximumTriangles) break;
        const glm::vec3 a = triangle.p[0], b = triangle.p[1], c = triangle.p[2];
        if (!Finite(a) || !Finite(b) || !Finite(c)) continue;
        const glm::vec3 cross = glm::cross(b - a, c - a);
        const float area = glm::length(cross);
        if (area < 1e-10f) continue;
        glm::vec3 normal = cross / area;
        // The given outward normal decides which side is the front.
        if (glm::dot(normal, triangle.normal) < 0.f) normal = -normal;
        if (glm::dot(normal, forward) < minimumFacing) continue;
        const glm::vec3 lift = normal * surfaceOffset;
        polygon = {glm::vec3(toLocal * glm::vec4(a + lift, 1.f)), glm::vec3(toLocal * glm::vec4(b + lift, 1.f)),
            glm::vec3(toLocal * glm::vec4(c + lift, 1.f))};
        // Sutherland-Hodgman against the six faces of the box.
        for (int axis = 0; axis < 3 && polygon.size() >= 3; ++axis)
            for (float side : {-1.f, 1.f})
            {
                clipped.clear();
                const auto inside = [&](const glm::vec3& p) { return side * p[axis] <= half[axis]; };
                for (size_t i = 0; i < polygon.size(); ++i)
                {
                    const glm::vec3& from = polygon[i];
                    const glm::vec3& to = polygon[(i + 1) % polygon.size()];
                    const bool fromIn = inside(from), toIn = inside(to);
                    if (fromIn) clipped.push_back(from);
                    if (fromIn != toIn)
                    {
                        const float t = (side * half[axis] - from[axis]) / (to[axis] - from[axis]);
                        clipped.push_back(from + (to - from) * t);
                    }
                }
                polygon.swap(clipped);
                if (polygon.size() < 3) break;
            }
        if (polygon.size() < 3) continue;
        const glm::vec3 localNormal = Unit(normalToLocal * normal, {0.f, 0.f, 1.f});
        // Tangent: the image's +U (local -X) laid on the face.
        glm::vec3 tangent = -right + normal * glm::dot(right, normal);
        tangent = Unit(glm::mat3(toLocal) * Unit(tangent, -right), {-1.f, 0.f, 0.f});
        // Keep the source's winding: compare the clipped polygon's turn with the normal.
        const glm::vec3 turn = glm::cross(polygon[1] - polygon[0], polygon[2] - polygon[0]);
        const glm::vec3 sourceTurn = glm::mat3(toLocal) * cross;
        const bool reverse = glm::dot(turn, sourceTurn) < 0.f;
        const auto vertex = [&](const glm::vec3& p) {
            Mesh::Vertex v{};
            for (int i = 0; i < 3; ++i) { v.pos[i] = p[i]; v.normal[i] = localNormal[i]; v.tangent[i] = tangent[i]; }
            v.tangent[3] = 1.f;
            v.uv[0] = .5f - p.x / width;
            v.uv[1] = .5f - p.y / height;
            return v;
        };
        for (size_t i = 1; i + 1 < polygon.size(); ++i)
        {
            vertices.push_back(vertex(polygon[0]));
            vertices.push_back(vertex(polygon[reverse ? i + 1 : i]));
            vertices.push_back(vertex(polygon[reverse ? i : i + 1]));
            ++count;
        }
    }
    return count;
}

bool Decal::IsPaintable(const Engine::Core::Object& object, const Mesh& mesh)
{
    if (mesh.instanceGenerator || mesh.UsesTerrainVertexFormat()) return false;
    if (object.GetComponent<SkinnedMesh>()) return false;
    // Another decal's generated mesh (its child) or this one's.
    if (object.runtimeOnly && object.Parent && object.Parent->GetComponent<Decal>()) return false;
    // A terrain's own chunks and collision copies: terrain is read from its heights.
    if (object.Parent && (object.Parent->GetComponent<Terrain>() || object.Parent->GetComponent<VolumeTerrain>()))
        return false;
    const Mesh* source = mesh.IsInstanced() ? mesh.GetInstanceSource() : &mesh;
    return source && source->GetVertexCount() > 0 && !source->UsesTerrainVertexFormat();
}

void Decal::ForEachPlacement(const Engine::Core::Object& object, const Mesh& mesh,
    const std::function<bool(const glm::vec3&, const glm::vec3&)>& worldBoxTest,
    const PlacementVisitor& visit)
{
    const glm::mat4 objectWorld = object.transform.GetWorldMatrix();
    const auto instanceMatrix = [](const Mesh::InstanceTransform& transform) {
        glm::mat4 instance(1.f);
        for (int row = 0; row < 3; ++row)
            for (int column = 0; column < 4; ++column)
                instance[column][row] = transform.rows[row][column];
        return instance;
    };
    const Mesh* source = mesh.GetInstanceSource();
    glm::vec3 sourceMin(0.f), sourceMax(0.f);
    const bool sourceBounded = source && source->HasBounds();
    if (sourceBounded) { sourceMin = source->GetBoundsMin(); sourceMax = source->GetBoundsMax(); }
    const auto passes = [&](const glm::mat4& world) {
        if (!worldBoxTest || !sourceBounded) return true;
        const Box box = TransformBox(sourceMin, sourceMax, world);
        return worldBoxTest(box.minimum, box.maximum);
    };
    if (!mesh.IsInstanced())
    {
        if (worldBoxTest && mesh.HasBounds())
        {
            const Box box = TransformBox(mesh.GetBoundsMin(), mesh.GetBoundsMax(), objectWorld);
            if (!worldBoxTest(box.minimum, box.maximum)) return;
        }
        visit(objectWorld, mesh, 0, SIZE_MAX);
        return;
    }
    if (mesh.UsesInstanceBlocks())
    {
        for (const auto& block : mesh.GetInstanceBlocks())
        {
            if (!block.data || (worldBoxTest && !worldBoxTest(block.minimum, block.maximum))) continue;
            for (const auto& transform : block.data->transforms)
            {
                const glm::mat4 world = objectWorld * instanceMatrix(transform);
                if (!passes(world)) continue;
                for (const auto& range : mesh.GetInstanceRanges())
                    visit(world, *source, range.firstVertex, range.vertexCount);
            }
        }
        return;
    }
    const auto& data = mesh.GetInstanceData();
    if (!data) return;
    for (const auto& range : mesh.GetInstanceRanges())
        for (size_t i = range.firstInstance;
             i < size_t(range.firstInstance) + range.instanceCount && i < data->transforms.size(); ++i)
        {
            const glm::mat4 world = objectWorld * instanceMatrix(data->transforms[i]);
            if (passes(world)) visit(world, *source, range.firstVertex, range.vertexCount);
        }
}

void Decal::CollectTriangles(std::vector<Triangle>& triangles, bool& incomplete) const
{
    triangles.clear();
    incomplete = false;
    if (!Owner || !Owner->GetScene()) return;
    auto& scene = *Owner->GetScene();
    const glm::mat4 world = Owner->transform.GetWorldMatrix();
    const glm::vec3 half(width * .5f, height * .5f, depth * .5f);
    const Box decalBox = TransformBox(-half, half, world);
    const auto overlaps = [&](const glm::vec3& minimum, const glm::vec3& maximum) {
        return Overlaps(minimum, maximum, decalBox.minimum, decalBox.maximum);
    };

    if (projectOnObjects)
    {
        const Engine::Core::Object* target = targetObjectName.empty() ? nullptr :
            Owner->FindObjectInSceneByName(targetObjectName);
        if (!targetObjectName.empty() && !target) incomplete = true;
        for (const auto& entry : scene.GetObjects())
        {
            const Engine::Core::Object* object = entry.get();
            if (!object || object == Owner) continue;
            const auto* mesh = object->GetComponent<Mesh>();
            if (!mesh || !IsPaintable(*object, *mesh)) continue;
            // Shared prefab parts stay disabled (their blocks draw them); any other object must be on.
            if (!mesh->UsesInstanceBlocks() && !object->IsEnabledInHierarchy()) continue;
            if (target)
            {
                bool inside = false;
                for (const auto* current = object; current && !inside; current = current->Parent)
                    inside = current == target;
                if (!inside) continue;
            }
            ForEachPlacement(*object, *mesh, overlaps,
                [&](const glm::mat4& placement, const Mesh& source, size_t first, size_t count) {
                    if (triangles.size() >= MaximumTriangles) return;
                    if (std::abs(glm::determinant(placement)) < 1e-12f) return;
                    // Test in the source's space first; transform only the triangles in the box.
                    const glm::mat4 toSource = glm::inverse(placement);
                    const Box local = TransformBox(-half, half, toSource * world);
                    const glm::mat3 normalToWorld = glm::transpose(glm::inverse(glm::mat3(placement)));
                    const auto& vertices = source.GetVertices();
                    const auto& indices = source.GetIndices();
                    const size_t elements = indices.empty() ? vertices.size() : indices.size();
                    const size_t begin = std::min(first, elements);
                    const size_t end = count == SIZE_MAX ? elements : std::min(elements, first + count);
                    for (size_t i = begin; i + 2 < end; i += 3)
                    {
                        uint32_t ids[3];
                        for (int k = 0; k < 3; ++k)
                            ids[k] = indices.empty() ? uint32_t(i + k) : indices[i + k];
                        if (ids[0] >= vertices.size() || ids[1] >= vertices.size() || ids[2] >= vertices.size())
                            continue;
                        glm::vec3 p[3], normal(0.f);
                        glm::vec3 minimum(FLT_MAX), maximum(-FLT_MAX);
                        for (int k = 0; k < 3; ++k)
                        {
                            const auto& v = vertices[ids[k]];
                            p[k] = {v.pos[0], v.pos[1], v.pos[2]};
                            normal += glm::vec3(v.normal[0], v.normal[1], v.normal[2]);
                            minimum = glm::min(minimum, p[k]);
                            maximum = glm::max(maximum, p[k]);
                        }
                        if (!Overlaps(minimum, maximum, local.minimum, local.maximum)) continue;
                        Triangle triangle;
                        for (int k = 0; k < 3; ++k) triangle.p[k] = glm::vec3(placement * glm::vec4(p[k], 1.f));
                        // No usable vertex normals: the face as wound (counter-clockwise front).
                        if (glm::dot(normal, normal) < 1e-12f) normal = glm::cross(p[1] - p[0], p[2] - p[0]);
                        triangle.normal = Unit(normalToWorld * normal, {0.f, 1.f, 0.f});
                        triangles.push_back(triangle);
                        if (triangles.size() >= MaximumTriangles) return;
                    }
                });
        }
    }

    if (projectOnTerrain)
    {
        const auto& managers = scene.GetComponents<TerrainManager>();
        if (!managers.empty())
        {
            const glm::vec2 extent(decalBox.maximum.x - decalBox.minimum.x, decalBox.maximum.z - decalBox.minimum.z);
            const float spacing = std::max({terrainSpacing, .02f,
                std::max(extent.x, extent.y) / float(MaximumTerrainSamples - 1)});
            const int columns = std::max(2, int(std::ceil(extent.x / spacing)) + 1);
            const int rows = std::max(2, int(std::ceil(extent.y / spacing)) + 1);
            std::vector<float> heights(size_t(columns) * rows, std::numeric_limits<float>::quiet_NaN());
            size_t found = 0;
            const auto at = [&](int column, int row) {
                return glm::vec2(decalBox.minimum.x + extent.x * float(column) / float(columns - 1),
                    decalBox.minimum.z + extent.y * float(row) / float(rows - 1));
            };
            for (int row = 0; row < rows; ++row)
                for (int column = 0; column < columns; ++column)
                {
                    const glm::vec2 xz = at(column, row);
                    for (const auto* manager : managers)
                    {
                        double height = 0.0;
                        if (manager && manager->TryGetHeightAtWorldPosition({xz.x, 0.0, xz.y}, height))
                        {
                            heights[size_t(row) * columns + column] = float(height);
                            ++found;
                            break;
                        }
                    }
                }
            // Some samples found and some not: cells under the box are still streaming in.
            if (found > 0 && found < heights.size()) incomplete = true;
            for (int row = 0; row + 1 < rows && triangles.size() < MaximumTriangles; ++row)
                for (int column = 0; column + 1 < columns; ++column)
                {
                    const auto point = [&](int c, int r) {
                        const glm::vec2 xz = at(c, r);
                        return glm::vec3(xz.x, heights[size_t(r) * columns + c], xz.y);
                    };
                    const glm::vec3 p00 = point(column, row), p10 = point(column + 1, row);
                    const glm::vec3 p01 = point(column, row + 1), p11 = point(column + 1, row + 1);
                    const auto add = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
                        if (!Finite(a) || !Finite(b) || !Finite(c)) return;
                        const float low = std::min({a.y, b.y, c.y}), high = std::max({a.y, b.y, c.y});
                        if (high < decalBox.minimum.y || low > decalBox.maximum.y) return;
                        Triangle triangle{{a, b, c}, glm::vec3(0.f, 1.f, 0.f)};
                        triangles.push_back(triangle);
                    };
                    add(p00, p01, p11);
                    add(p00, p11, p10);
                }
        }
    }
}

void Decal::PrepareGeometry(IGraphicsProvider* provider)
{
    if (!Owner || !Owner->GetScene()) return;
    auto* scene = Owner->GetScene();
    auto* output = scene->FindObjectById(m_outputId);
    uint64_t signature = 1469598103934665603ull;
    const auto settings = Engine::Serialization::JsonWrite(Serialize());
    Hash(signature, settings.data(), settings.size());
    const uint64_t ownerRevision = Owner->transform.GetWorldRevision();
    Hash(signature, &ownerRevision, sizeof(ownerRevision));
    const auto* material = Owner->GetComponent<Material>();
    const auto materialSettings = material ? Engine::Serialization::JsonWrite(material->Serialize()) : std::string{};
    Hash(signature, materialSettings.data(), materialSettings.size());
    const bool enabled = Owner->IsEnabledInHierarchy();
    Hash(signature, &enabled, sizeof(enabled));
    const bool retry = m_retryAt > 0.0 && Seconds() >= m_retryAt;
    if (!retry && signature == m_signature && provider == m_provider && (!m_outputId || output)) return;
    if (!retry) m_retries = 0;
    m_signature = signature; m_provider = provider; m_retryAt = 0.0;

    std::vector<Triangle> triangles;
    bool incomplete = false;
    if (enabled) CollectTriangles(triangles, incomplete);
    std::vector<Mesh::Vertex> vertices;
    const size_t count = BuildFromTriangles(triangles, Owner->transform.GetWorldMatrix(), vertices);
    // Nothing yet, or terrain under the box still loading: look again in a
    // moment, for at most half a minute after a change.
    if (enabled && (count == 0 || incomplete) && m_retries < 15) { m_retryAt = Seconds() + 2.0; ++m_retries; }
    if (count == 0)
    {
        if (output) output->enabled = false;
        m_message = enabled ? "No surface in the decal's box yet." : "Disabled.";
        return;
    }
    if (!output)
    {
        output = scene->AddObject("Decal (generated)");
        output->runtimeOnly = true;
        scene->SetParentLocal(output, Owner);
        m_outputId = scene->GetObjectId(output);
        output->AddComponent<Mesh>();
    }
    output->enabled = true;
    auto* mesh = output->GetComponent<Mesh>();
    if (!mesh->SetAuthoredVertices(std::move(vertices)))
    {
        output->enabled = false;
        m_message = "Generated mesh failed validation.";
        return;
    }
    if (provider) mesh->CreateBuffer(provider->GetBufferFactory());
    auto* copy = output->GetComponent<Material>();
    if (!copy) copy = output->AddComponent<Material>();
    if (material)
        copy->Deserialize(material->Serialize());
    else
    {
        copy->Deserialize(Material().Serialize());
        copy->SetBaseColorTexture(image);
        copy->diffuseColor = tint;
        copy->baseColorAlpha = std::clamp(opacity, 0.f, 1.f);
        copy->useVertexColors = false;
        copy->metallicFactor = 0.f;
        copy->roughnessFactor = std::clamp(roughness, 0.f, 1.f);
        copy->alphaMode = "Blend";
    }
    // A decal never casts a shadow, and shows from either side of a thin wall's face.
    copy->castsShadows = false;
    copy->doubleSided = true;
    copy->OnAfterDeserialize(provider);
    m_message = std::to_string(count) + " triangles";
}

void Decal::OnDestroy()
{
    if (Owner && Owner->GetScene() && m_outputId)
        Owner->GetScene()->QueueRemoveObject(m_outputId);
    m_outputId = 0;
}

std::vector<Engine::Core::Component::Action> Decal::GetActions()
{
    return { { "Rebuild Decal", "Project the decal onto the surfaces again", [this]
    {
        m_signature = 0;
        return ActionResult{ true, false, "The decal rebuilds at the next update" };
    } } };
}

bool Decal::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = DrawAssetPathPicker(ui, this, "image", "Image", "texture", image);
    changed = ui.ColorEdit3("Tint", &tint.x) || changed;
    changed = ui.SliderFloat("Opacity", &opacity, 0.f, 1.f) || changed;
    changed = ui.SliderFloat("Roughness", &roughness, 0.f, 1.f) || changed;
    changed = ui.DragFloat("Width (m)", &width, .01f, .01f, 1000.f) || changed;
    changed = ui.DragFloat("Height (m)", &height, .01f, .01f, 1000.f) || changed;
    changed = ui.DragFloat("Projection Depth (m)", &depth, .01f, .01f, 100.f) || changed;
    changed = ui.DragFloat("Surface Offset (m)", &surfaceOffset, .001f, 0.f, 1.f) || changed;
    changed = ui.SliderFloat("Maximum Angle", &maximumAngle, 0.f, 89.f) || changed;
    changed = ui.Checkbox("Project on Objects", &projectOnObjects) || changed;
    changed = ui.Checkbox("Project on Terrain", &projectOnTerrain) || changed;
    char target[256]{};
    std::snprintf(target, sizeof(target), "%s", targetObjectName.c_str());
    if (ui.InputText("Target Object (empty = any)", target, sizeof(target))) { targetObjectName = target; changed = true; }
    changed = ui.DragFloat("Terrain Sample Spacing (m)", &terrainSpacing, .01f, .02f, 10.f) || changed;
    changed = DrawAction(ui, "Rebuild Decal") || changed;
    ui.DisabledLabel("The image spans X (width) and Y (height); it is projected along Z.");
    ui.DisabledLabel("Add a Material here to paint with your own material instead of the image.");
    if (!m_message.empty()) ui.ValueLabel("Geometry", m_message.c_str());
    return changed;
}
}
