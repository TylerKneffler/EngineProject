#include "Core/Components/Light2D/ShadowCaster2D.h"
#include "Core/Components/Physics2D/Collider2D.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Sprite/Tilemap.h"
#include "Core/Physics2D/Physics2D.h"
#include "Core/Scene/Object.h"
#include <cstring>

namespace Engine::Components
{
ShadowCaster2D::ShadowCaster2D()
{
    SetTypeName(COMPONENT_TYPE_NAME(ShadowCaster2D));
    singlecomponent = true;
    RegisterField("selfShadows", selfShadows);
    RegisterFieldTooltip("selfShadows", "Off: its own sprite or tilemap is not shadowed by its outline, so a wall's face stays lit.");
}

void ShadowCaster2D::RebuildLocal()
{
    // Rebuilt when the collider, the tilemap's cells or the sprite's size change.
    const auto* collider = Owner ? Owner->GetComponent<Collider2D>() : nullptr;
    const auto* tilemap = Owner ? Owner->GetComponent<Tilemap>() : nullptr;
    const auto* sprite = Owner ? Owner->GetComponent<Sprite>() : nullptr;
    uint64_t signature = 1469598103934665603ull;
    const auto mix = [&](const void* data, size_t size)
    {
        const auto* bytes = static_cast<const unsigned char*>(data);
        for (size_t i = 0; i < size; ++i) signature = (signature ^ bytes[i]) * 1099511628211ull;
    };
    mix(&collider, sizeof(collider));
    if (collider) { const uint64_t revision = collider->GetConfigurationRevision(); mix(&revision, sizeof(revision)); }
    if (tilemap) { const uint64_t revision = tilemap->GetRevision(); mix(&revision, sizeof(revision)); }
    glm::vec2 size(0.f), pivot(0.f);
    if (!collider && sprite) { size = sprite->GetWorldSize(); pivot = sprite->GetPivotOffset(); }
    mix(&size, sizeof(size));
    mix(&pivot, sizeof(pivot));
    if (signature == m_signature) return;
    m_signature = signature;
    m_local.clear();
    const auto addLoop = [&](const std::vector<glm::vec2>& points, bool closed)
    {
        for (size_t i = 0; i + 1 < points.size(); ++i)
            m_local.emplace_back(points[i], points[i + 1]);
        if (closed && points.size() > 2)
            m_local.emplace_back(points.back(), points.front());
    };
    if (collider)
    {
        std::vector<std::vector<glm::vec2>> loops, lines;
        Engine::Physics2D::World::ColliderOutline(*collider, loops, lines);
        for (const auto& loop : loops) addLoop(loop, true);
        for (const auto& line : lines) addLoop(line, false);
        static constexpr const char* Shapes[] = { "Box", "Circle", "Capsule", "Polygon", "Edge", "Tilemap" };
        const int shape = static_cast<int>(collider->GetShape());
        m_source = std::string("collider (") + (shape >= 0 && shape < 6 ? Shapes[shape] : "?") + ")";
    }
    else if (sprite && size.x > 0.f && size.y > 0.f)
    {
        const glm::vec2 half = size * 0.5f;
        addLoop({ pivot + glm::vec2(-half.x, -half.y), pivot + glm::vec2(half.x, -half.y),
            pivot + glm::vec2(half.x, half.y), pivot + glm::vec2(-half.x, half.y) }, true);
        m_source = "sprite rectangle";
    }
    else
        m_source = "nothing";
}

void ShadowCaster2D::CollectSegments(std::vector<glm::vec4>& segments)
{
    if (!Owner) return;
    RebuildLocal();
    const glm::mat4 world = Owner->transform.GetWorldMatrix();
    for (const glm::vec4& segment : m_local)
    {
        const glm::vec4 a = world * glm::vec4(segment.x, segment.y, 0.f, 1.f);
        const glm::vec4 b = world * glm::vec4(segment.z, segment.w, 0.f, 1.f);
        segments.emplace_back(a.x, a.y, b.x, b.y);
    }
}
}
