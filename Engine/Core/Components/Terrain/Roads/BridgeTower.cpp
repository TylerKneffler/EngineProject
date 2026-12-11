#include "Core/Components/Terrain/Roads/BridgeTower.h"

#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"

#include <algorithm>
#include <cmath>

namespace Engine::Components
{
namespace
{
struct BridgeTowerRegistration
{
    BridgeTowerRegistration() { Engine::Serialization::RegisterComponentType<BridgeTower>("BridgeTower"); }
} registration;

void Mix(uint64_t& hash, const void* data, size_t size)
{
    for (size_t i = 0; i < size; ++i)
        hash = (hash ^ static_cast<const uint8_t*>(data)[i]) * 1099511628211ull;
}

using namespace BridgeParts;

// A leg's corner at height y: across x (+ outward from the bridge's centre
// for the outer face), along z.
struct Leg
{
    float centre, width0, depth0, width1, depth1, height;
    glm::vec3 Corner(int i, float y) const
    {
        const float t = std::clamp(y / std::max(height, 1.f), 0.f, 1.f);
        const float w = .5f * (width0 + (width1 - width0) * t), d = .5f * (depth0 + (depth1 - depth0) * t);
        const float sx = (i == 1 || i == 2) ? 1.f : -1.f, sz = (i >= 2) ? 1.f : -1.f;
        return {centre + sx * w, y, sz * d};
    }
    float HalfWidth(float y) const
    {
        const float t = std::clamp(y / std::max(height, 1.f), 0.f, 1.f);
        return .5f * (width0 + (width1 - width0) * t);
    }
};
}

BridgeTower::BridgeTower()
{
    SetTypeName(COMPONENT_TYPE_NAME(BridgeTower));
    RegisterField("style", style, "Tower");
    RegisterField("material", material, "Tower");
    RegisterField("height", height, "Tower");
    RegisterField("width", width, "Tower");
    RegisterField("legWidth", legWidth, "Tower");
    RegisterField("legDepth", legDepth, "Tower");
    RegisterField("taper", taper, "Tower");
    RegisterField("deckHeight", deckHeight, "Tower");
    RegisterField("clearance", clearance, "Tower");
    RegisterField("levels", levels, "Tower");
    RegisterField("strutDepth", strutDepth, "Tower");
    RegisterField("bracing", bracing, "Tower");
    RegisterField("colliders", colliders, "Tower");
    RegisterFieldTooltip("style", "Portal: plated legs and deep struts (Manhattan, Williamsburg). Lattice: open legs of "
        "four braced posts (George Washington). Lift: a lift span's tower, lattice legs and a sheave house on top.");
    RegisterFieldTooltip("height", "Metres from the tower's foot (this object) to the cable saddles.");
    RegisterFieldTooltip("width", "Metres between the legs' centres, across the bridge.");
    RegisterFieldTooltip("legWidth", "A leg's size across the bridge at its foot.");
    RegisterFieldTooltip("legDepth", "A leg's size along the bridge at its foot.");
    RegisterFieldTooltip("taper", "Share of a leg's size lost from the foot to the top.");
    RegisterFieldTooltip("deckHeight", "Metres from the foot to the deck's top (a strut carries it from below).");
    RegisterFieldTooltip("clearance", "Metres over the deck kept open between the legs (no strut or brace).");
    RegisterFieldTooltip("levels", "Struts between the legs above the clearance (the top one under the saddles).");
}

BridgeParts::Part BridgeTower::BuildGeometry() const
{
    Part out;
    const float h = std::max(height, 5.f);
    const float keep = std::clamp(1.f - taper, .2f, 1.f);
    const bool lattice = style == "Lattice" || style == "Lift";
    for (const float side : {-1.f, 1.f})
    {
        const Leg leg{side * .5f * width, legWidth, legDepth, legWidth * keep, legDepth * keep, h};
        if (!lattice)
        {
            const glm::vec3 bottom[4] = {leg.Corner(0, 0.f), leg.Corner(1, 0.f), leg.Corner(2, 0.f), leg.Corner(3, 0.f)};
            const glm::vec3 top[4] = {leg.Corner(0, h), leg.Corner(1, h), leg.Corner(2, h), leg.Corner(3, h)};
            Frustum(out, bottom, top);
            // Vertical stiffeners down the plated faces (the riveted panels' lines).
            for (const float f : {-.25f, .25f})
            {
                const float z0 = f * legDepth, z1 = f * legDepth * keep;
                Beam(out, {leg.centre + side * .5f * legWidth, 0.f, z0},
                    {leg.centre + side * .5f * legWidth * keep, h, z1}, .3f, .3f);
            }
        }
        else
        {
            // Four corner posts, braced on every face, panel by panel.
            const float post = std::max(.35f, .12f * legWidth);
            for (int i = 0; i < 4; ++i) Beam(out, leg.Corner(i, 0.f), leg.Corner(i, h), post, post);
            const float panel = std::max(4.f, 1.4f * legWidth);
            const int panels = std::max(1, int(std::round(h / panel)));
            for (int k = 0; k < panels; ++k)
            {
                const float y0 = h * float(k) / float(panels), y1 = h * float(k + 1) / float(panels);
                for (int i = 0; i < 4; ++i)
                {
                    const int j = (i + 1) % 4;
                    Beam(out, leg.Corner(i, y1), leg.Corner(j, y1), .6f * post, .6f * post);
                    Beam(out, leg.Corner(i, y0), leg.Corner(j, y1), .45f * post, .45f * post);
                    Beam(out, leg.Corner(j, y0), leg.Corner(i, y1), .45f * post, .45f * post);
                }
            }
        }
        // The saddle housing on the leg's top.
        const float hw = leg.HalfWidth(h) + .4f, hd = .5f * legDepth * keep + .6f;
        Box(out, {leg.centre - hw, h, -hd}, {leg.centre + hw, h + 3.f, hd});
    }
    // Struts between the legs' inner faces: one under the deck, then levels up
    // from the clearance to the top; X bracing between successive struts.
    const auto inner = [&](float y)
    {
        const Leg leg{.5f * width, legWidth, legDepth, legWidth * keep, legDepth * keep, h};
        return .5f * width - leg.HalfWidth(y) + .05f;
    };
    std::vector<float> struts;
    if (deckHeight > strutDepth + 1.f && deckHeight < h) struts.push_back(deckHeight - .5f * strutDepth - 1.f);
    const float first = std::min(deckHeight + clearance + .5f * strutDepth, h - .5f * strutDepth);
    const int count = std::max(levels, 1);
    for (int k = 0; k < count; ++k)
    {
        const float t = count == 1 ? 1.f : float(k) / float(count - 1);
        struts.push_back(first + (h - .5f * strutDepth - first) * t);
    }
    const float strutAlong = std::max(1.f, .6f * legDepth * keep);
    for (const float y : struts)
    {
        const float x = inner(y);
        if (lattice)
        {
            // A trussed strut: two chords and diagonals between them.
            const float half = .5f * strutDepth;
            for (const float dy : {-half, half}) Beam(out, {-x, y + dy, 0.f}, {x, y + dy, 0.f}, .5f, .5f);
            const int bays = std::max(2, int(std::round(2.f * x / std::max(strutDepth, 1.f))));
            for (int b = 0; b < bays; ++b)
            {
                const float x0 = -x + 2.f * x * float(b) / float(bays), x1 = -x + 2.f * x * float(b + 1) / float(bays);
                Beam(out, {x0, y + (b % 2 ? half : -half), 0.f}, {x1, y + (b % 2 ? -half : half), 0.f}, .35f, .35f);
            }
        }
        else
            Box(out, {-x, y - .5f * strutDepth, -.5f * strutAlong}, {x, y + .5f * strutDepth, .5f * strutAlong});
    }
    if (bracing)
        for (size_t k = 1; k < struts.size(); ++k)
        {
            const float y0 = struts[k - 1] + .5f * strutDepth, y1 = struts[k] - .5f * strutDepth;
            if (y0 < deckHeight + clearance || y1 - y0 < 2.f) continue;
            const float x0 = inner(y0), x1 = inner(y1);
            for (const float z : {-.3f * strutAlong, .3f * strutAlong})
            {
                Beam(out, {-x0, y0, z}, {x1, y1, z}, .6f, .6f);
                Beam(out, {x0, y0, z}, {-x1, y1, z}, .6f, .6f);
            }
        }
    if (style == "Lift")
    {
        // The sheave house over both legs.
        const float hx = .5f * width + .5f * legWidth * keep + .8f, hd = .5f * legDepth * keep + 1.f;
        Box(out, {-hx, h + 3.f, -hd}, {hx, h + 7.f, hd});
    }
    return out;
}

void BridgeTower::Clear()
{
    if (Owner && Owner->GetScene())
        for (const uint64_t child : m_children) Owner->GetScene()->QueueRemoveObject(child);
    m_children.clear();
}

void BridgeTower::OnDestroy()
{
    Clear();
}

void BridgeTower::PrepareGeometry(IGraphicsProvider* provider)
{
    if (!Owner || !Owner->GetScene() || !provider) return;
    if (Owner->GetScene()->IsIncrementalRestoreActive()) return;
    uint64_t signature = 1469598103934665603ull;
    const float fields[] = {height, width, legWidth, legDepth, taper, deckHeight, clearance, float(levels), strutDepth,
        bracing ? 1.f : 0.f, colliders ? 1.f : 0.f, Owner->IsEnabledInHierarchy() ? 1.f : 0.f};
    Mix(signature, fields, sizeof(fields));
    Mix(signature, style.data(), style.size());
    Mix(signature, "|", 1);
    Mix(signature, material.data(), material.size());
    if (signature == m_signature) return;
    m_signature = signature;
    Clear();
    if (!Owner->IsEnabledInHierarchy()) return;
    if (const uint64_t child = AddChild(*Owner, BuildGeometry(), "steel", material, colliders, provider))
        m_children.push_back(child);
}
}
