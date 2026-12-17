#include "Editor/Core/View/Views/Scene/ImpostorPick.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Components/Mesh/Impostor.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Scene/Object.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <unordered_map>

namespace Engine::Editor
{
using Engine::Components::ImpostorLayout;

namespace
{
struct Entry
{
    uint64_t geometry = 0;
    std::string texture;
    std::shared_ptr<const ImpostorPick> pick;
};
std::unordered_map<const Engine::Components::Mesh*, Entry>& Cache()
{
    static std::unordered_map<const Engine::Components::Mesh*, Entry> cache;
    return cache;
}
}

bool ImpostorPick::IsImpostor(const Engine::Core::Object& object)
{
    const auto* material = object.GetComponent<Engine::Components::Material>();
    return material && material->impostorBillboard;
}

void ImpostorPick::ClearCache() { Cache().clear(); }

std::shared_ptr<const ImpostorPick> ImpostorPick::For(const Engine::Core::Object& object,
    const Engine::Components::Mesh& source)
{
    const auto* material = object.GetComponent<Engine::Components::Material>();
    if (!material || !material->impostorBillboard) return nullptr;
    const std::string texture = material->baseColorTexture ? material->baseColorTexture->GetFilePath() : std::string();
    auto& entry = Cache()[&source];
    if (entry.pick && entry.geometry == source.GetAuthoredGeometryRevision() && entry.texture == texture) return entry.pick;
    entry.geometry = source.GetAuthoredGeometryRevision();
    entry.texture = texture;
    entry.pick.reset();
    // What the baker wrote in every vertex (ImpostorBaker.cpp): centre and radius, views, layout.
    const auto& vertices = source.GetVertices();
    if (vertices.empty() || vertices.front().uvChannels[3][0] < .5f) return nullptr;
    const auto& vertex = vertices.front();
    auto pick = std::make_shared<ImpostorPick>();
    pick->m_center = { vertex.uvChannels[2][0], vertex.uvChannels[2][1], vertex.uvChannels[2][2] };
    pick->m_radius = vertex.uvChannels[2][3];
    pick->m_views = int(vertex.uvChannels[3][0] + .5f);
    pick->m_layout = int(vertex.uvChannels[3][2] + .5f);
    pick->m_cutoff = material->alphaCutoff;
    if (material->baseColorTexture)
    {
        // Decoded apart from the render texture and dropped again: the mask below is kept.
        const auto decoded = Engine::Components::Texture::DecodeDetached(texture);
        static const std::vector<uint8_t> none;
        const auto& pixels = decoded ? decoded->GetPixels() : none;
        const int width = decoded ? int(decoded->GetWidth()) : 0, height = decoded ? int(decoded->GetHeight()) : 0;
        if (width > 0 && width == height && pixels.size() >= size_t(width) * size_t(height) * 4u)
        {
            const int step = std::max(1, width / 1024);
            pick->m_side = width / step;
            pick->m_alpha.resize(size_t(pick->m_side) * size_t(pick->m_side));
            for (int y = 0; y < pick->m_side; ++y)
                for (int x = 0; x < pick->m_side; ++x)
                {
                    uint8_t most = 0;
                    for (int v = 0; v < step; ++v)
                        for (int u = 0; u < step; ++u)
                            most = std::max(most, pixels[(size_t(y * step + v) * size_t(width) + size_t(x * step + u)) * 4u + 3u]);
                    pick->m_alpha[size_t(y) * size_t(pick->m_side) + size_t(x)] = most;
                }
        }
    }
    entry.pick = std::move(pick);
    return entry.pick;
}

float ImpostorPick::Intersect(const glm::mat4& world, const glm::vec3& origin, const glm::vec3& direction, float reach) const
{
    const glm::vec3 center(world * glm::vec4(m_center, 1.f));
    const glm::vec3 worldX(world[0]), worldY(world[1]);
    const float radius = m_radius * glm::length(worldX);
    const glm::vec3 toEye = origin - center;
    const float along = -glm::dot(toEye, direction);
    const float slack = std::max(along, 0.f) * reach;
    if (radius <= 0.f || glm::length(worldY) < 1e-6f || along <= 0.f ||
        glm::dot(toEye, toEye) - along * along > (radius + slack) * (radius + slack)) return FLT_MAX;
    // As the vertex shader: the object's frame, the view nearest the eye's direction, its plane.
    const glm::vec3 axis = glm::normalize(worldY), objectX = glm::normalize(worldX);
    const glm::vec3 objectZ = glm::normalize(glm::cross(objectX, axis));
    const auto layout = ImpostorLayout(m_layout);
    glm::vec3 local(glm::dot(toEye, objectX), glm::dot(toEye, axis), glm::dot(toEye, objectZ));
    if (layout != ImpostorLayout::Sphere) local.y = std::max(local.y, 0.f);
    local /= std::max(std::abs(local.x) + std::abs(local.y) + std::abs(local.z), 1e-6f);
    const auto sign = [](float value) { return value >= 0.f ? 1.f : -1.f; };
    const float last = float(m_views - 1);
    float cells = float(m_views);
    glm::vec2 cell(0.f);
    glm::vec3 view(0.f, 0.f, 1.f);
    if (layout == ImpostorLayout::Hemisphere || layout == ImpostorLayout::Sphere)
    {
        glm::vec2 encoded;
        if (layout == ImpostorLayout::Hemisphere)
            encoded = glm::vec2(local.x + local.z, local.x - local.z) * .5f + .5f;
        else
        {
            glm::vec2 folded(local.x, local.z);
            if (local.y < 0.f)
                folded = { (1.f - std::abs(local.z)) * sign(local.x), (1.f - std::abs(local.x)) * sign(local.z) };
            encoded = folded * .5f + .5f;
        }
        cell = glm::clamp(glm::round(glm::clamp(encoded, 0.f, 1.f) * last), 0.f, last);
        const glm::vec2 at = cell / std::max(last, 1.f);
        if (layout == ImpostorLayout::Hemisphere)
        {
            const float x = at.x + at.y - 1.f, z = at.x - at.y;
            view = { x, std::max(1.f - std::abs(x) - std::abs(z), 0.f), z };
        }
        else
        {
            glm::vec2 p = at * 2.f - 1.f;
            const float height = 1.f - std::abs(p.x) - std::abs(p.y);
            if (height < 0.f) p = { (1.f - std::abs(p.y)) * sign(p.x), (1.f - std::abs(p.x)) * sign(p.y) };
            view = { p.x, height, p.y };
        }
    }
    else if (layout == ImpostorLayout::Ring)
    {
        constexpr float turn = 6.2831853f;
        cells = std::ceil(std::sqrt(float(m_views)) - 1e-4f);
        const float around = std::atan2(local.z, local.x) / turn + 1.f;
        const float index = std::fmod(std::round((around - std::floor(around)) * float(m_views)), float(m_views));
        cell = { std::fmod(index, cells), std::floor(index / cells) };
        view = { std::cos(index / float(m_views) * turn), 0.f, std::sin(index / float(m_views) * turn) };
    }
    else
    {
        cells = 1.f;
        if (local.x * local.x + local.z * local.z > 1e-8f) view = { local.x, 0.f, local.z };
    }
    view = glm::normalize(view);
    const glm::vec3 forward = glm::normalize(objectX * view.x + axis * view.y + objectZ * view.z);
    const glm::vec3 right = glm::normalize(glm::cross(std::abs(view.y) > .999f ? -objectZ : axis, forward));
    const glm::vec3 up = glm::cross(forward, right);
    const float facing = glm::dot(direction, forward);
    if (std::abs(facing) < 1e-4f) return FLT_MAX;
    const float distance = -glm::dot(toEye, forward) / facing;
    if (distance <= 0.f) return FLT_MAX;
    const glm::vec3 offset = origin + direction * distance - center;
    const glm::vec2 plane(glm::dot(offset, right) / radius, glm::dot(offset, up) / radius);
    if (m_alpha.empty()) return glm::length(plane) <= 1.f + slack / radius ? distance : FLT_MAX;
    // Any solid texel of this view within reach.
    const float pixels = float(m_side) / cells;
    const glm::vec2 middle((plane.x + 1.f) * .5f * pixels, (1.f - plane.y) * .5f * pixels);
    const float around = std::clamp(slack / radius * .5f * pixels, .5f, pixels * .5f);
    const int low = 0, high = int(pixels) - 1;
    const int x0 = std::max(low, int(std::floor(middle.x - around))), x1 = std::min(high, int(std::floor(middle.x + around)));
    const int y0 = std::max(low, int(std::floor(middle.y - around))), y1 = std::min(high, int(std::floor(middle.y + around)));
    const uint8_t cutoff = uint8_t(std::clamp(m_cutoff, .02f, 1.f) * 255.f);
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            if (m_alpha[size_t(cell.y * pixels + float(y)) * size_t(m_side) + size_t(cell.x * pixels + float(x))] >= cutoff)
                return distance;
    return FLT_MAX;
}
}
