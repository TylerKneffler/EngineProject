#pragma once

#include "Core/Serialization/Json.h"

#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace Engine::Core { class IInspectorUi; class Object; }

namespace Engine::Components
{
class TerrainManager;

// Objects a project streams with a TerrainManager's cells, besides the
// engine's object layers (a city's assembled buildings): made under a cell's
// object when it loads and gone with it when it unloads. A project registers a
// factory (EngineExtensions.h) and every TerrainManager owns one instance per
// factory; settings are saved among the manager's own fields and shown in its
// inspector.
class TerrainCellContent
{
public:
    using Cell = std::pair<int, int>;
    using JsonValue = Engine::Serialization::JsonValue;
    virtual ~TerrainCellContent() = default;

    // Its settings, as fields of the manager's serialized object.
    virtual void Serialize(JsonValue& manager) const = 0;
    virtual void Deserialize(const JsonValue& manager) = 0;
    // True when a setting changed.
    virtual bool DrawInspector(Engine::Core::IInspectorUi&) { return false; }

    // A cell was loaded: make its objects under cellObject.
    virtual void RestoreCell(Cell cell, Engine::Core::Object& cellObject) = 0;
    // Editor: write a loaded cell's content when it was edited. True when written.
    virtual bool SaveCell(Cell cell, const Engine::Core::Object& cellObject) = 0;
    // The cell is being unloaded (SaveCell ran before).
    virtual void ForgetCell(Cell cell) = 0;
    // Whether a loaded cell's content draws. Until it does the cell's far
    // stand-ins (object layers with drawNear off) stay in the far blocks.
    virtual bool IsCellBuilt(const Engine::Core::Object& cellObject) const = 0;

    using Factory = std::function<std::unique_ptr<TerrainCellContent>(TerrainManager&)>;
    static void Register(Factory factory);
    static std::vector<std::unique_ptr<TerrainCellContent>> CreateAll(TerrainManager& manager);
};
}
