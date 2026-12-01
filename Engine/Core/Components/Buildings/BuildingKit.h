#pragma once

#include "Core/Components/Component.h"
#include <cstdint>
#include <string>
#include <vector>

class IGraphicsProvider;
namespace Engine::Core { class Object; }

namespace Engine::Components
{
// Variations of a building (.md/buildings_notes.md): slots, each a set of
// layers, a layer a set of the building's own objects (its window bays in white
// sashes, its shopfronts with red signs, an awning, a fire escape). In each slot
// one layer shows and the slot's other layers are hidden; objects in no layer
// always show. A layer holds an object with everything under it, so a group of
// parts is one entry. One prefab placed many times can then look different at
// each placement; the hidden parts cost nothing to draw and the shown ones share
// meshes, so the variations still draw instanced.
//
// A slot shows a chosen layer, or one picked by placement (-1: from the
// object's world position and the seed), so copies of a prefab vary on their
// own; a placed copy can override its choices like any prefab property.
//
// Editor: drag objects from the Hierarchy onto a layer, or onto "new layer"
// to make a variation of them (with the inspector locked, a dragged object of
// a multi-selection brings the whole selection).
class BuildingKit final : public Engine::Core::Component
{
public:
    BuildingKit();

    struct Layer
    {
        std::string name;
        // Objects under this one, as paths of names ("Windows/floor_window 3";
        // "name#2" is the second sibling of that name).
        std::vector<std::string> objects;
    };
    struct Slot
    {
        std::string name;
        std::vector<Layer> layers;
        int selected = -1;   // -1: by placement
    };
    std::vector<Slot> slots;
    uint32_t seed = 0;       // mixed into the by-placement choice
    // Editing aid (not saved): every layer shows.
    bool showAllLayers = false;

    // The layer a slot shows (its choice, or by placement). -1: no layers.
    int Chosen(size_t slot) const;
    // Shows the chosen layers' objects and hides the slots' other layers'.
    // Returns how many objects changed.
    size_t Apply();
    // Called each frame before drawing (SceneFramePreparation): applies on change.
    void PrepareGeometry(IGraphicsProvider* provider);

    // A path from this object to one below it ("" for this object itself or one
    // outside it), and back.
    std::string PathOf(const Engine::Core::Object* object) const;
    Engine::Core::Object* Find(const std::string& path) const;
    // Adds objects (below this one) to a slot's layer, or to a new layer when
    // layer is -1 (named after the first object). An object already covered by
    // another of the layer's entries (its parent is in) is skipped; entries
    // under an added object are dropped (it covers them). Returns the layer, -1
    // when nothing could be added.
    int AddObjects(size_t slot, int layer, const std::vector<Engine::Core::Object*>& objects);

    JsonValue Serialize() const override;
    void Deserialize(const JsonValue& value) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
    bool RequiresUpdate() const override { return false; }

private:
    uint64_t Signature() const;
    uint64_t m_applied = 0;
};
}
