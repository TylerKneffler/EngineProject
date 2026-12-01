#pragma once

#include "Core/Components/Component.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <vector>

class IGraphicsProvider;

namespace Engine::Components
{
// Interchangeable versions of a building (.md/buildings_notes.md): slots, each
// a list of options (meshes or materials) that stand in for each other, such
// as a tenement's ground floor (shops, a raised window), its window bays or its
// cornice. Every mesh or material under this object whose asset is one of a
// slot's options shows the slot's chosen option, so one prefab placed many
// times can look different at each placement. The options are shared assets
// (one GPU buffer per mesh), so the versions still draw instanced.
//
// A slot's choice is an option index, or "by placement" (-1): picked from the
// object's world position and the seed, so copies of a prefab vary on their
// own; a placed copy can override its choices like any prefab property.
class BuildingKit final : public Engine::Core::Component
{
public:
    BuildingKit();

    struct Option
    {
        std::string name;
        std::string asset;   // a .mesh (or any mesh file) or a .material
    };
    struct Slot
    {
        std::string name;
        std::vector<Option> options;
        int selected = -1;   // -1: by placement
    };
    std::vector<Slot> slots;
    uint32_t seed = 0;       // mixed into the by-placement choice

    // The option a slot shows (its selection, or by placement). -1: no options.
    int Chosen(size_t slot) const;
    // Shows the chosen options on the meshes and materials below this object.
    // Returns how many were changed.
    size_t Apply(IGraphicsProvider* provider);
    // Called each frame before drawing (SceneFramePreparation): applies when a
    // choice, the options or the placement changed.
    void PrepareGeometry(IGraphicsProvider* provider);

    JsonValue Serialize() const override;
    void Deserialize(const JsonValue& value) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
    bool RequiresUpdate() const override { return false; }

private:
    uint64_t Signature() const;
    uint64_t m_applied = 0;
};
}
