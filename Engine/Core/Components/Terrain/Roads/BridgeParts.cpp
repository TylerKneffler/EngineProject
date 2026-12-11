#include "Core/Components/Terrain/Roads/BridgeParts.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/Json.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/constants.hpp>

namespace Engine::Components::BridgeParts
{
void Part::Append(const Part& other)
{
    positions.insert(positions.end(), other.positions.begin(), other.positions.end());
    normals.insert(normals.end(), other.normals.begin(), other.normals.end());
}

void Triangle(Part& out, glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 na, glm::vec3 nb, glm::vec3 nc,
    glm::vec3 outward)
{
    if (glm::dot(glm::cross(b - a, c - a), outward) < 0.f)
    {
        std::swap(b, c);
        std::swap(nb, nc);
    }
    out.positions.insert(out.positions.end(), {a, b, c});
    out.normals.insert(out.normals.end(), {na, nb, nc});
}

namespace
{
// Two axes across a direction: the first horizontal where the direction
// allows (across a cable lying in the y-z plane, the x axis).
void Across(glm::vec3 direction, glm::vec3& u, glm::vec3& v)
{
    const glm::vec3 reference = std::abs(direction.y) < .95f ? glm::vec3(0.f, 1.f, 0.f) : glm::vec3(1.f, 0.f, 0.f);
    u = glm::normalize(glm::cross(direction, reference));   // horizontal for a non-vertical member
    v = glm::normalize(glm::cross(u, direction));
}

void Quad(Part& out, glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d, glm::vec3 outward)
{
    const glm::vec3 n = glm::normalize(outward);
    Triangle(out, a, b, c, n, n, n, outward);
    Triangle(out, a, c, d, n, n, n, outward);
}
}

void Tube(Part& out, const std::vector<glm::vec3>& path, float radius, int sides)
{
    if (path.size() < 2 || radius <= 0.f) return;
    sides = std::max(sides, 3);
    std::vector<std::vector<glm::vec3>> rings(path.size()), normals(path.size());
    std::vector<glm::vec3> tangents(path.size());
    for (size_t i = 0; i < path.size(); ++i)
    {
        const glm::vec3 a = path[i == 0 ? 0 : i - 1], b = path[std::min(i + 1, path.size() - 1)];
        tangents[i] = glm::length(b - a) > 1.e-6f ? glm::normalize(b - a) : glm::vec3(0.f, 0.f, 1.f);
        glm::vec3 u, v;
        Across(tangents[i], u, v);
        for (int k = 0; k < sides; ++k)
        {
            const float angle = glm::two_pi<float>() * float(k) / float(sides);
            const glm::vec3 direction = std::cos(angle) * u + std::sin(angle) * v;
            rings[i].push_back(path[i] + direction * radius);
            normals[i].push_back(direction);
        }
    }
    for (size_t i = 0; i + 1 < path.size(); ++i)
        for (int k = 0; k < sides; ++k)
        {
            const int l = (k + 1) % sides;
            const glm::vec3 outward = normals[i][k] + normals[i][l];
            Triangle(out, rings[i][k], rings[i + 1][k], rings[i][l], normals[i][k], normals[i + 1][k], normals[i][l],
                outward);
            Triangle(out, rings[i][l], rings[i + 1][k], rings[i + 1][l], normals[i][l], normals[i + 1][k],
                normals[i + 1][l], outward);
        }
    for (const size_t end : {size_t(0), path.size() - 1})
    {
        const glm::vec3 facing = end == 0 ? -tangents[0] : tangents[end];
        for (int k = 1; k + 1 < sides; ++k)
            Triangle(out, rings[end][0], rings[end][k], rings[end][k + 1], facing, facing, facing, facing);
    }
}

void Frustum(Part& out, const glm::vec3 (&bottom)[4], const glm::vec3 (&top)[4])
{
    glm::vec3 centre(0.f);
    for (int i = 0; i < 4; ++i) centre += bottom[i] + top[i];
    centre /= 8.f;
    for (int i = 0; i < 4; ++i)
    {
        const int j = (i + 1) % 4;
        const glm::vec3 middle = .25f * (bottom[i] + bottom[j] + top[i] + top[j]);
        glm::vec3 normal = glm::cross(bottom[j] - bottom[i], top[i] - bottom[i]);
        if (glm::dot(normal, middle - centre) < 0.f) normal = -normal;
        Quad(out, bottom[i], bottom[j], top[j], top[i], normal);
    }
    const glm::vec3 up = glm::cross(top[1] - top[0], top[2] - top[0]);
    const float facing = glm::dot(up, .25f * (top[0] + top[1] + top[2] + top[3]) - centre) >= 0.f ? 1.f : -1.f;
    Quad(out, top[0], top[1], top[2], top[3], up * facing);
    Quad(out, bottom[0], bottom[1], bottom[2], bottom[3], -up * facing);
}

void Beam(Part& out, glm::vec3 a, glm::vec3 b, float width, float depth)
{
    const glm::vec3 along = b - a;
    if (glm::length(along) < 1.e-4f || width <= 0.f || depth <= 0.f) return;
    glm::vec3 u, v;
    Across(glm::normalize(along), u, v);
    u *= .5f * width;
    v *= .5f * depth;
    const glm::vec3 bottom[4] = {a - u - v, a + u - v, a + u + v, a - u + v};
    const glm::vec3 top[4] = {b - u - v, b + u - v, b + u + v, b - u + v};
    Frustum(out, bottom, top);
}

void Box(Part& out, glm::vec3 low, glm::vec3 high)
{
    const glm::vec3 bottom[4] = {{low.x, low.y, low.z}, {high.x, low.y, low.z}, {high.x, low.y, high.z},
        {low.x, low.y, high.z}};
    const glm::vec3 top[4] = {{low.x, high.y, low.z}, {high.x, high.y, low.z}, {high.x, high.y, high.z},
        {low.x, high.y, high.z}};
    Frustum(out, bottom, top);
}

uint64_t AddChild(Engine::Core::Object& owner, const Part& part, const std::string& name,
    const std::string& material, bool collide, Engine::Graphics::IGraphicsProvider* provider)
{
    auto* scene = owner.GetScene();
    if (part.positions.empty() || !scene || !provider) return 0;
    using Vertex = Mesh::Vertex;
    std::vector<Vertex> vertices;
    vertices.reserve(part.positions.size());
    for (size_t i = 0; i < part.positions.size(); ++i)
    {
        const glm::vec3 p = part.positions[i], n = part.normals[i];
        glm::vec3 tangent = std::abs(n.x) < .9f ? glm::cross(n, glm::vec3(1.f, 0.f, 0.f))
                                                : glm::cross(n, glm::vec3(0.f, 1.f, 0.f));
        tangent = glm::normalize(tangent);
        Vertex v{};
        for (int k = 0; k < 3; ++k) { v.pos[k] = p[k]; v.normal[k] = n[k]; v.tangent[k] = tangent[k]; }
        v.tangent[3] = 1.f;
        v.uv[0] = p.z + p.x;
        v.uv[1] = p.y;
        for (int k = 0; k < 4; ++k) v.color[k] = 1.f;
        vertices.push_back(v);
    }
    auto* object = scene->AddObject(owner.name + " " + name);
    object->runtimeOnly = true;
    scene->SetParentLocal(object, &owner);
    auto* mesh = object->AddComponent<Mesh>();
    if (!mesh->SetAuthoredVertices(std::move(vertices)))
    {
        scene->QueueRemoveObject(scene->GetObjectId(object));
        return 0;
    }
    mesh->CreateBuffer(provider->GetBufferFactory());
    auto* surface = object->AddComponent<Material>();
    auto json = Engine::Serialization::JsonValue::MakeObject();
    json.Set("materialAsset", Engine::Serialization::JsonValue(material));
    surface->Deserialize(json);
    surface->OnAfterDeserialize(provider);
    if (collide)
    {
        auto* collider = object->AddComponent<MeshObjectCollider>();
        collider->convex = false;
        auto* body = object->AddComponent<RigidBody>();
        body->bodyType = "Static";
        body->useGravity = false;
    }
    return scene->GetObjectId(object);
}
}
