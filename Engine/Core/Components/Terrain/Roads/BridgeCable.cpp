#include "Core/Components/Terrain/Roads/BridgeCable.h"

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
struct BridgeCableRegistration
{
    BridgeCableRegistration() { Engine::Serialization::RegisterComponentType<BridgeCable>("BridgeCable"); }
} registration;

void Mix(uint64_t& hash, const void* data, size_t size)
{
    for (size_t i = 0; i < size; ++i)
        hash = (hash ^ static_cast<const uint8_t*>(data)[i]) * 1099511628211ull;
}

using BridgeParts::Tube;
}

BridgeCable::BridgeCable()
{
    SetTypeName(COMPONENT_TYPE_NAME(BridgeCable));
    RegisterField("cableMaterial", cableMaterial, "Cable");
    RegisterField("riggingMaterial", riggingMaterial, "Cable");
    RegisterField("span", span, "Cable");
    RegisterField("rise", rise, "Cable");
    RegisterField("sag", sag, "Cable");
    RegisterField("diameter", diameter, "Cable");
    RegisterField("step", step, "Cable");
    RegisterField("sides", sides, "Cable");
    RegisterField("colliders", colliders, "Cable");
    RegisterField("deckHeight", deckHeight, "Suspenders");
    RegisterField("deckRise", deckRise, "Suspenders");
    RegisterField("deckCrown", deckCrown, "Suspenders");
    RegisterField("suspenderSpacing", suspenderSpacing, "Suspenders");
    RegisterField("suspenderDiameter", suspenderDiameter, "Suspenders");
    RegisterField("suspenderClearance", suspenderClearance, "Suspenders");
    RegisterField("startStays", startStays, "Stays");
    RegisterField("endStays", endStays, "Stays");
    RegisterField("stayReach", stayReach, "Stays");
    RegisterField("stayOffset", stayOffset, "Stays");
    RegisterField("stayDiameter", stayDiameter, "Stays");
    RegisterField("handropes", handropes, "Maintenance");
    RegisterField("handropeHeight", handropeHeight, "Maintenance");
    RegisterField("handropeSpread", handropeSpread, "Maintenance");
    RegisterField("handropeDiameter", handropeDiameter, "Maintenance");
    RegisterField("stanchionSpacing", stanchionSpacing, "Maintenance");
    RegisterFieldTooltip("span", "Metres from this object (a tower saddle or an anchorage) along its +z axis to the "
        "cable's far end.");
    RegisterFieldTooltip("rise", "Metres the far end stands above this object (negative: below).");
    RegisterFieldTooltip("sag", "Metres the cable hangs below the straight line between its ends at mid-span.");
    RegisterFieldTooltip("diameter", "Metres: the main cable's diameter (Brooklyn 0.40, George Washington 0.91).");
    RegisterFieldTooltip("step", "Metres between the cable's cross-sections.");
    RegisterFieldTooltip("sides", "Faces around the cable.");
    RegisterFieldTooltip("colliders", "The cable and its bands collide (a person can stand on the cable).");
    RegisterFieldTooltip("deckHeight", "Metres below this object where the suspenders and stays meet the deck.");
    RegisterFieldTooltip("deckRise", "Metres the deck climbs over the span (the suspenders' feet follow it).");
    RegisterFieldTooltip("deckCrown", "Metres the deck rises at mid-span above the straight line between its ends "
        "(a cambered deck, Brooklyn's main span).");
    RegisterFieldTooltip("suspenderSpacing", "Metres between vertical suspenders; 0: none.");
    RegisterFieldTooltip("suspenderClearance", "No suspender where the cable runs closer than this to the deck.");
    RegisterFieldTooltip("startStays", "Diagonal stays fanning from this end down to the deck (Brooklyn).");
    RegisterFieldTooltip("endStays", "Diagonal stays fanning from the far end down to the deck.");
    RegisterFieldTooltip("stayReach", "Metres along the deck from its end to where the farthest stay lands.");
    RegisterFieldTooltip("stayOffset", "Metres in from the span's end where the stays leave, at the cable's height "
        "there less its diameter (half a tower's thickness: the tower's face).");
    RegisterFieldTooltip("handropes", "Maintenance handropes: two ropes on stanchions over the cable's top, from end to "
        "end, as inspectors use to walk the cable.");
    RegisterFieldTooltip("handropeHeight", "Metres from the cable's top to the handropes.");
    RegisterFieldTooltip("handropeSpread", "Metres from the cable's centre line to each handrope, sideways.");
    RegisterFieldTooltip("stanchionSpacing", "Metres between the handropes' stanchions.");
}

float BridgeCable::CableHeightAt(float z) const
{
    const float length = std::max(span, .1f);
    const float t = std::clamp(z / length, 0.f, 1.f);
    return rise * t - 4.f * sag * t * (1.f - t);
}

float BridgeCable::DeckHeightAt(float z) const
{
    const float t = std::clamp(z / std::max(span, .1f), 0.f, 1.f);
    return -deckHeight + deckRise * t + 4.f * deckCrown * t * (1.f - t);
}

BridgeCable::Geometry BridgeCable::BuildGeometry() const
{
    Geometry out;
    const float length = span;
    if (length < 1.f || diameter <= 0.f) return out;
    const float radius = .5f * diameter;
    const int sections = std::max(2, int(std::ceil(length / std::max(step, .25f))));
    const auto at = [&](float z) { return glm::vec3(0.f, CableHeightAt(z), z); };
    const auto tangentAt = [&](float z)
    {
        const float h = std::min(.5f, .5f * length);
        return glm::normalize(at(std::min(z + h, length)) - at(std::max(z - h, 0.f)));
    };
    std::vector<glm::vec3> path;
    for (int i = 0; i <= sections; ++i) path.push_back(at(length * float(i) / float(sections)));
    Tube(out.cable, path, radius, sides);

    // Suspenders, each under a band on the cable.
    const int thin = 6;
    if (suspenderSpacing > .25f)
        for (float z = suspenderSpacing; z < length - .5f * suspenderSpacing; z += suspenderSpacing)
        {
            const glm::vec3 centre = at(z);
            const float deck = DeckHeightAt(z);
            const float top = centre.y - .9f * radius;
            if (top - deck < std::max(suspenderClearance, 0.f)) continue;
            const glm::vec3 along = tangentAt(z);
            Tube(out.cable, {centre - along * .22f, centre + along * .22f}, 1.12f * radius, sides);
            Tube(out.rigging, {glm::vec3(0.f, top, z), glm::vec3(0.f, deck, z)}, .5f * suspenderDiameter, thin);
            ++out.suspenders;
        }

    // Stays fanning from the ends (under the cable, `stayOffset` in from the
    // end: a tower's face), landing evenly from there out to `stayReach`.
    const float reach = std::clamp(stayReach, 1.f, length);
    const float offset = std::clamp(stayOffset, 0.f, .5f * reach);
    const auto fan = [&](int count, bool fromStart)
    {
        for (int j = 0; j < count; ++j)
        {
            const float distance = offset + (reach - offset) * float(j + 1) / float(count);
            const float zEnd = fromStart ? offset : length - offset;
            const float zLand = fromStart ? distance : length - distance;
            const glm::vec3 top = at(zEnd) - glm::vec3(0.f, diameter, 0.f);
            const glm::vec3 foot(0.f, DeckHeightAt(zLand), zLand);
            if (top.y - foot.y < 1.f) continue;
            Tube(out.rigging, {top, foot}, .5f * stayDiameter, thin);
            ++out.stays;
        }
    };
    fan(std::max(startStays, 0), true);
    fan(std::max(endStays, 0), false);

    // Handropes over the cable on stanchions (a post on the cable's top and a
    // crossbar carrying both ropes).
    if (handropes && handropeHeight > 0.f)
    {
        const float lift = radius + handropeHeight;
        for (const float side : {-1.f, 1.f})
        {
            std::vector<glm::vec3> rope;
            for (const auto& p : path) rope.push_back(p + glm::vec3(side * handropeSpread, lift, 0.f));
            Tube(out.rigging, rope, .5f * handropeDiameter, thin);
        }
        const float spacing = std::max(stanchionSpacing, 1.f);
        const int posts = std::max(1, int(std::round(length / spacing)));
        for (int i = 0; i <= posts; ++i)
        {
            const float z = length * float(i) / float(posts);
            const glm::vec3 p = at(z);
            Tube(out.rigging, {p + glm::vec3(0.f, .8f * radius, 0.f), p + glm::vec3(0.f, lift + .03f, 0.f)}, .025f, thin);
            Tube(out.rigging, {p + glm::vec3(-handropeSpread - .03f, lift, 0.f),
                p + glm::vec3(handropeSpread + .03f, lift, 0.f)}, .02f, thin);
            ++out.stanchions;
        }
    }
    return out;
}

void BridgeCable::Clear()
{
    if (Owner && Owner->GetScene())
        for (const uint64_t child : m_children) Owner->GetScene()->QueueRemoveObject(child);
    m_children.clear();
}

void BridgeCable::OnDestroy()
{
    Clear();
}

void BridgeCable::PrepareGeometry(IGraphicsProvider* provider)
{
    if (!Owner || !Owner->GetScene() || !provider) return;
    auto* scene = Owner->GetScene();
    if (scene->IsIncrementalRestoreActive()) return;
    uint64_t signature = 1469598103934665603ull;
    const float fields[] = {span, rise, sag, diameter, deckHeight, deckRise, deckCrown, suspenderSpacing, suspenderDiameter,
        suspenderClearance, float(startStays), float(endStays), stayReach, stayOffset, stayDiameter, handropes ? 1.f : 0.f,
        handropeHeight, handropeSpread, handropeDiameter, stanchionSpacing, step, float(sides), colliders ? 1.f : 0.f,
        Owner->IsEnabledInHierarchy() ? 1.f : 0.f};
    Mix(signature, fields, sizeof(fields));
    Mix(signature, cableMaterial.data(), cableMaterial.size());
    Mix(signature, "|", 1);
    Mix(signature, riggingMaterial.data(), riggingMaterial.size());
    if (signature == m_signature) return;
    m_signature = signature;
    Clear();
    if (!Owner->IsEnabledInHierarchy()) return;

    const auto geometry = BuildGeometry();
    const auto add = [&](const Part& part, const std::string& name, const std::string& materialPath, bool collide)
    {
        if (const uint64_t child = BridgeParts::AddChild(*Owner, part, name, materialPath, collide, provider))
            m_children.push_back(child);
    };
    add(geometry.cable, "cable", cableMaterial, colliders);
    add(geometry.rigging, "rigging", riggingMaterial, false);
}
}
