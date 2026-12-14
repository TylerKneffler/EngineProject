#include "Core/Components/Terrain/Roads/BridgeTruss.h"

#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/constants.hpp>

namespace Engine::Components
{
namespace
{
struct BridgeTrussRegistration
{
    BridgeTrussRegistration() { Engine::Serialization::RegisterComponentType<BridgeTruss>("BridgeTruss"); }
} registration;

void Mix(uint64_t& hash, const void* data, size_t size)
{
    for (size_t i = 0; i < size; ++i)
        hash = (hash ^ static_cast<const uint8_t*>(data)[i]) * 1099511628211ull;
}

using namespace BridgeParts;
}

BridgeTruss::BridgeTruss()
{
    SetTypeName(COMPONENT_TYPE_NAME(BridgeTruss));
    RegisterField("placement", placement, "Truss");
    RegisterField("style", style, "Truss");
    RegisterField("profile", profile, "Truss");
    RegisterField("material", material, "Truss");
    RegisterField("span", span, "Truss");
    RegisterField("width", width, "Truss");
    RegisterField("height", height, "Truss");
    RegisterField("panel", panel, "Truss");
    RegisterField("member", member, "Truss");
    RegisterField("deckDepth", deckDepth, "Truss");
    RegisterField("clearance", clearance, "Truss");
    RegisterField("colliders", colliders, "Truss");
    RegisterFieldTooltip("placement", "Through: the trusses beside the roadway, braced over it. Deck: under the deck.");
    RegisterFieldTooltip("style", "Pratt: verticals and diagonals. Warren: alternating diagonals only.");
    RegisterFieldTooltip("profile", "Flat; Camelback (rising to mid-span); Cantilever (deepest at both ends, the "
        "Queensboro); Arch (Deck only: ribs springing under the deck's ends, spandrel columns).");
    RegisterFieldTooltip("span", "Metres along this object's +z axis.");
    RegisterFieldTooltip("width", "Metres between the two trusses' centre lines.");
    RegisterFieldTooltip("height", "The trusses' depth (an arch's rise) in metres.");
    RegisterFieldTooltip("panel", "Metres between panel points.");
    RegisterFieldTooltip("deckDepth", "The deck's thickness under its top: floor beams and deck trusses start below it.");
    RegisterFieldTooltip("clearance", "Metres over the deck: no bracing across a through truss lower than this.");
}

float BridgeTruss::DepthAt(float t) const
{
    t = std::clamp(t, 0.f, 1.f);
    const float h = std::max(height, .5f);
    if (profile == "Camelback") return h * (.65f + .35f * std::sin(glm::pi<float>() * t));
    if (profile == "Cantilever") return h * (.35f + .65f * std::abs(std::cos(glm::pi<float>() * t)));
    return h;
}

BridgeParts::Part BridgeTruss::BuildGeometry() const
{
    Part out;
    const float length = span;
    if (length < 2.f || width < 1.f) return out;
    const int panels = std::max(2, int(std::round(length / std::max(panel, 1.f))));
    const float chord = std::max(member, .1f), web = .7f * chord;
    const bool through = placement != "Deck";
    const bool arch = profile == "Arch" && !through;
    const float base = -std::max(deckDepth, 0.f);     // the deck's underside
    const auto z = [&](int k) { return length * float(k) / float(panels); };
    for (const float side : {-.5f * width, .5f * width})
    {
        // Each truss: lower and upper chord points at the panel points.
        std::vector<glm::vec3> low(panels + 1), high(panels + 1);
        for (int k = 0; k <= panels; ++k)
        {
            const float t = float(k) / float(panels);
            if (through)
            {
                low[k] = {side, base + .5f * chord, z(k)};
                high[k] = {side, low[k].y + DepthAt(t), z(k)};
            }
            else if (arch)
            {
                high[k] = {side, base - .5f * chord, z(k)};
                const float rise = std::max(height, 1.f) * (1.f - 4.f * t * (1.f - t));
                low[k] = {side, high[k].y - rise - .5f * chord, z(k)};
            }
            else
            {
                high[k] = {side, base - .5f * chord, z(k)};
                low[k] = {side, high[k].y - DepthAt(t), z(k)};
            }
        }
        for (int k = 0; k < panels; ++k)
        {
            Beam(out, low[k], low[k + 1], chord, chord * (arch ? 1.8f : 1.f));
            Beam(out, high[k], high[k + 1], chord, chord);
        }
        if (arch)
        {
            // Spandrel columns from the rib to the deck.
            for (int k = 1; k < panels; ++k)
                if (high[k].y - low[k].y > 1.f) Beam(out, low[k], high[k], web, web);
            continue;
        }
        const bool pratt = style != "Warren";
        for (int k = 0; k <= panels; ++k)
            if (pratt || k == 0 || k == panels) Beam(out, low[k], high[k], k == 0 || k == panels ? chord : web, web);
        for (int k = 0; k < panels; ++k)
        {
            if (pratt)
            {
                // Diagonals slope down towards mid-span (tension under load).
                const bool firstHalf = (k + .5f) < .5f * float(panels);
                if (firstHalf) Beam(out, high[k], low[k + 1], web, web);
                else Beam(out, low[k], high[k + 1], web, web);
            }
            else if (k % 2 == 0) Beam(out, low[k], high[k + 1], web, web);
            else Beam(out, high[k], low[k + 1], web, web);
        }
    }
    // Floor beams across under the deck at each panel point (the trusses' bottoms
    // for a through truss, the upper chords' for a deck truss).
    for (int k = 0; k <= panels; ++k)
    {
        const float y = through ? base + .5f * chord : base - .5f * chord;
        Beam(out, {-.5f * width, y, z(k)}, {.5f * width, y, z(k)}, web, chord);
    }
    // A through truss's top bracing: struts and X braces across where it clears the roadway.
    if (through)
        for (int k = 0; k <= panels; ++k)
        {
            const float t = float(k) / float(panels);
            const float y = base + .5f * chord + DepthAt(t);
            if (y < clearance) continue;
            Beam(out, {-.5f * width, y, z(k)}, {.5f * width, y, z(k)}, web, web);
            if (k < panels)
            {
                const float y1 = base + .5f * chord + DepthAt(float(k + 1) / float(panels));
                if (y1 < clearance) continue;
                Beam(out, {-.5f * width, y, z(k)}, {.5f * width, y1, z(k + 1)}, .6f * web, .6f * web);
                Beam(out, {.5f * width, y, z(k)}, {-.5f * width, y1, z(k + 1)}, .6f * web, .6f * web);
            }
        }
    return out;
}

void BridgeTruss::Clear()
{
    if (Owner && Owner->GetScene())
        for (const uint64_t child : m_children) Owner->GetScene()->QueueRemoveObject(child);
    m_children.clear();
}

void BridgeTruss::OnDestroy()
{
    Clear();
}

void BridgeTruss::PrepareGeometry(IGraphicsProvider* provider)
{
    if (!Owner || !Owner->GetScene() || !provider) return;
    if (Owner->GetScene()->IsIncrementalRestoreActive()) return;
    uint64_t signature = 1469598103934665603ull;
    const float fields[] = {span, width, height, panel, member, deckDepth, clearance, colliders ? 1.f : 0.f,
        Owner->IsEnabledInHierarchy() ? 1.f : 0.f};
    Mix(signature, fields, sizeof(fields));
    for (const std::string* text : {&placement, &style, &profile, &material})
    {
        Mix(signature, text->data(), text->size());
        Mix(signature, "|", 1);
    }
    if (signature == m_signature) return;
    m_signature = signature;
    Clear();
    if (!Owner->IsEnabledInHierarchy()) return;
    if (const uint64_t child = AddChild(*Owner, BuildGeometry(), "steel", material, colliders, provider))
        m_children.push_back(child);
}
}
