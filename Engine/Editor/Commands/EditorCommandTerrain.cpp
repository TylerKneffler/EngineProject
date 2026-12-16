#include "pch.h"
#include "Editor/Commands/EditorCommandTerrain.h"

#include "Core/Components/Path/SplineGround.h"
#include "Core/Components/Terrain/Data/TerrainSurfaceSample.h"
#include "Core/Components/Terrain/Terrain.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/Core/View/Views/PropertiesView.h"
#include "Editor/State/EditorState.h"
#include "Editor/State/EditorViewState.h"

#include <cmath>
#include <cstdlib>
#include <filesystem>

namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Components::Terrain;
using Engine::Components::TerrainManager;
using Engine::Core::Object;

namespace
{
void Take(CommandTerrain& target, Object* object)
{
    if (!object) return;
    auto* terrain = object->GetComponent<Terrain>();
    target.manager = object->GetComponent<TerrainManager>();
    for (Object* parent = terrain ? object->Parent : nullptr; parent && !target.manager; parent = parent->Parent)
        target.manager = parent->GetComponent<TerrainManager>();
    target.terrain = target.manager ? nullptr : terrain;
    target.root = target.manager ? target.manager->Owner : terrain ? object : nullptr;
}
}

CommandTerrain::CommandTerrain(const EditorCommandContext& context, const CommandArguments& arguments, bool edit)
{
    scene = CommandScene(context, error);
    if (!scene) return;
    if (arguments.Has("terrain"))
    {
        Object* object = FindObject(*scene, arguments.String("terrain"), error);
        if (!object) return;
        Take(*this, object);
        if (!root) error = ObjectPath(*object) + " has no Terrain or TerrainManager.";
    }
    else
    {
        Take(*this, EditorViewState::For(*scene).selectedObject);
        if (!root)
            if (auto* found = Engine::Path::FindGroundManager(*scene, "")) Take(*this, found->Owner);
        if (!root)
            for (auto* found : scene->GetComponents<Terrain>())
                if (found && found->Owner && !root) Take(*this, found->Owner);
        if (!root) error = "The scene has no terrain: add a TerrainManager or Terrain component to an object ('engine component add').";
    }
    if (error.empty() && edit && scene->HasStarted())
        error = "Terrain cannot be edited while the scene plays. 'engine play stop' first.";
}

glm::dvec3 CommandTerrain::ToLocal(const glm::dvec3& world) const
{
    return glm::dvec3(glm::inverse(root->transform.GetWorldMatrixD()) * glm::dvec4(world, 1.));
}

glm::dvec3 CommandTerrain::ToWorld(const glm::dvec3& local) const
{
    return glm::dvec3(root->transform.GetWorldMatrixD() * glm::dvec4(local, 1.));
}

std::optional<CommandTerrain::Ground> CommandTerrain::GroundAt(double x, double z) const
{
    if (manager)
    {
        const auto field = manager->GetTerrainField();
        const auto surface = field ? field->SurfaceAt(static_cast<float>(x), static_cast<float>(z)) : std::nullopt;
        if (!surface) return std::nullopt;
        return Ground{ surface->height, surface->normal };
    }
    if (x < 0. || z < 0. || x > terrain->cellsX * terrain->cellWidth || z > terrain->cellsY * terrain->cellDepth)
        return std::nullopt;
    float height = 0.f;
    glm::vec3 normal(0.f, 1.f, 0.f);
    if (!Engine::Components::SampleTerrainSurface(terrain->heights, terrain->cellsX, terrain->cellsY,
            terrain->cellWidth, terrain->cellDepth, static_cast<float>(x), static_cast<float>(z), height, &normal))
        return std::nullopt;
    return Ground{ height, normal };
}

std::pair<int, int> CommandTerrain::CellAt(double x, double z) const
{
    if (!manager) return { 0, 0 };
    const double spanX = double(manager->cellsX) * manager->cellWidth, spanZ = double(manager->cellsY) * manager->cellDepth;
    if (spanX <= 0. || spanZ <= 0.) return { 0, 0 };
    return { static_cast<int>(std::floor(x / spanX)), static_cast<int>(std::floor(z / spanZ)) };
}

Terrain* CommandTerrain::LoadedCellAt(double x, double z) const
{
    if (!manager) return terrain;
    const auto cell = CellAt(x, z);
    return manager->GetLoadedCell(cell.first, cell.second);
}

const Terrain* CommandTerrain::AnyCell() const
{
    if (!manager) return terrain;
    for (const auto& [cell, loaded] : manager->GetLoadedCells()) if (loaded) return loaded;
    return nullptr;
}

bool CommandTerrain::ReadPoints(const std::vector<std::string>& texts, std::vector<glm::dvec3>& points,
    std::string& problem) const
{
    for (const auto& text : texts)
    {
        std::vector<double> numbers;
        const bool height = ReadNumbers(text, 3, numbers);
        if (!height && !ReadNumbers(text, 2, numbers))
        {
            problem = "'" + text + "' is not a point. Write x,z, or x,y,z for a height of its own: 12,-30.";
            return false;
        }
        glm::dvec3 local = ToLocal({ numbers[0], height ? numbers[1] : 0., numbers[height ? 2 : 1] });
        if (!height)
        {
            const auto ground = GroundAt(local.x, local.z);
            if (!ground)
            {
                problem = "There is no terrain at " + text + ". 'engine terrain get' shows where it is.";
                return false;
            }
            local.y = ground->height;
        }
        points.push_back(local);
    }
    return true;
}

std::vector<std::string> CommandTerrain::PaintLayerNames() const
{
    std::vector<std::string> names;
    const auto add = [&](const std::string& material)
    { names.push_back(material.empty() ? "(no material)" : std::filesystem::path(material).stem().string()); };
    // As painted: a loaded cell's list, as the Scene View's layer choice shows.
    if (const Terrain* cell = AnyCell()) for (const auto& layer : cell->layers) add(layer.material);
    else if (manager) for (const auto& layer : manager->terrainLayers) add(layer.material);
    return names;
}

bool CommandTerrain::FindPaintLayer(const std::string& text, int& layer, std::string& problem) const
{
    const auto names = PaintLayerNames();
    char* end = nullptr;
    const long number = std::strtol(text.c_str(), &end, 10);
    if (!text.empty() && !*end && number >= 0 && number < static_cast<long>(names.size()))
    {
        layer = static_cast<int>(number);
        return true;
    }
    const std::string wanted = Lower(std::filesystem::path(text).stem().string());
    for (size_t index = 0; index < names.size(); ++index)
        if (Lower(names[index]) == wanted) { layer = static_cast<int>(index); return true; }
    problem = "The terrain has no paint layer '" + text + "'." + (names.empty() ? " It has none."
        : " It has " + Joined(names) + ", numbered from 0.");
    return false;
}

CommandArgument TerrainArgument()
{
    return { "terrain", ArgumentType::String, "the object with the Terrain or TerrainManager (the selected one, else the scene's first)" };
}

bool ReadNumbers(const std::string& text, size_t count, std::vector<double>& numbers)
{
    numbers.clear();
    const char* at = text.c_str();
    while (true)
    {
        char* end = nullptr;
        const double number = std::strtod(at, &end);
        if (end == at || !std::isfinite(number)) return false;
        numbers.push_back(number);
        while (*end == ' ') ++end;
        if (!*end) return numbers.size() == count;
        if (*end != ',') return false;
        at = end + 1;
    }
}

CommandOutcome FinishTerrainEdit(EditorCommandContext& context, const CommandTerrain& target, std::string text, JsonValue data)
{
    if (auto* properties = context.state.GetProperties()) properties->NotifyEdited(*target.root);
    if (auto* console = context.state.GetConsole()) console->AddLog(ConsoleView::Level::Info, "[Terrain] " + text);
    return FinishEdit(context, std::move(text), std::move(data));
}
}
