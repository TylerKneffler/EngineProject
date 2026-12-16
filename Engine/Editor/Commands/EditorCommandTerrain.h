#pragma once

#include "Core/Components/Terrain/Objects/TerrainObjectLayer.h"
#include "Editor/Commands/EditorCommandScene.h"

#include <optional>

namespace Engine::Components { class Terrain; class TerrainManager; }

// What the terrain commands share.
namespace Engine::Editor
{
// The terrain a command acts on: the named object's, the selected one, else the
// scene's first Terrain Manager or Terrain. A cell of a manager is edited
// through its manager, as in the Scene View.
struct CommandTerrain
{
    Engine::Scene::Scene* scene = nullptr;
    Engine::Components::TerrainManager* manager = nullptr;
    Engine::Components::Terrain* terrain = nullptr;     // only without a manager
    Engine::Core::Object* root = nullptr;               // the object of either
    std::string error;

    // `edit`: refuse while the scene plays, when terrain cannot be edited.
    CommandTerrain(const EditorCommandContext& context, const Engine::Commands::CommandArguments& arguments, bool edit);
    bool Ok() const { return error.empty(); }

    glm::dvec3 ToLocal(const glm::dvec3& world) const;
    glm::dvec3 ToWorld(const glm::dvec3& local) const;
    // The top of the ground at a local X/Z, volume edits included; none off the terrain.
    struct Ground { double height = 0.; glm::vec3 normal{ 0.f, 1.f, 0.f }; };
    std::optional<Ground> GroundAt(double x, double z) const;
    // A local point's cell (0, 0 for a single Terrain), and its Terrain when it is loaded.
    std::pair<int, int> CellAt(double x, double z) const;
    Engine::Components::Terrain* LoadedCellAt(double x, double z) const;
    // A loaded cell, which has the paint layers as they are painted; null without one.
    const Engine::Components::Terrain* AnyCell() const;
    // "x,z", or "x,y,z" for a height of its own, in world space; gives local points.
    bool ReadPoints(const std::vector<std::string>& texts, std::vector<glm::dvec3>& points, std::string& error) const;
    // A paint layer by number, or by its material's file name.
    bool FindPaintLayer(const std::string& text, int& layer, std::string& error) const;
    std::vector<std::string> PaintLayerNames() const;
};

// The --terrain argument CommandTerrain reads.
Engine::Commands::CommandArgument TerrainArgument();

// Several numbers in one word: "10,20,40,50". False unless there are `count`.
bool ReadNumbers(const std::string& text, size_t count, std::vector<double>& numbers);

// Reports an edit of the terrain as its inspector does, then FinishEdit.
Engine::Commands::CommandOutcome FinishTerrainEdit(EditorCommandContext& context, const CommandTerrain& target,
    std::string text, Engine::Commands::JsonValue data = Engine::Commands::JsonValue::MakeObject());
}
