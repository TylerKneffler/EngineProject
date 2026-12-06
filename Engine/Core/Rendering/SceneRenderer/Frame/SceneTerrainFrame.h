#pragma once
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Scene/Object.h"

#include <glm/glm.hpp>
#include <vector>

namespace Engine::Graphics { class IGraphicsProvider; }

namespace Engine::Rendering
{
// A terrain manager's render parameters for one prepared frame (plan A1,
// todo.md "frame as a pipeline"): what terrain draws read from their
// manager, so recording neither looks the manager up per draw nor calls its
// texture-building getters (macro colour map, trails) while recording.
struct TerrainManagerFrame
{
    using Manager = Engine::Components::TerrainManager;
    const Engine::Core::Object* owner = nullptr;   // matched against a draw's ancestors
    Manager* manager = nullptr;                    // the sun shadow map (still read while recording)
    int volumeSteepLayer = 0;
    Manager::DistantCover distantCover;
    bool distantGrass = false, reliefMapping = false, reliefShadows = false;
    bool fastRuntimeLighting = false, stochasticTerrainVariation = false;
    bool terrainMacroColorEnabled = false, measurementGrid = false;
    bool distantPaintActive = false, longRangeShadows = false;
    int loadedRadius = 0, farRadius = 0, cellsX = 0, cellsY = 0;
    float cellWidth = 0.f, cellDepth = 0.f;
    float macroColorNear = 0.f, macroColorFar = 0.f, farCanopyDistance = 0.f, canopyRelief = 0.f;
    Engine::Components::VolumeTerrain::RockSlice farRock;
    Manager::MacroColorBinding macro;
    Manager::TrailGpuData trails;
    glm::dvec3 origin{0.0};
    bool virtualTexture = false;
    int virtualTextureLevels = 1, virtualTextureResolution = 64;
    float virtualTextureTexelMillimetres = 0.f;

    // Owner thread: builds or polls the manager's maps as the draws did.
    static TerrainManagerFrame Capture(Manager& manager, Engine::Graphics::IGraphicsProvider* provider)
    {
        TerrainManagerFrame frame;
        frame.owner = manager.Owner;
        frame.manager = &manager;
        frame.volumeSteepLayer = manager.volumeSteepLayer;
        frame.distantCover = manager.GetDistantCover();
        frame.distantGrass = manager.distantGrass;
        frame.reliefMapping = manager.reliefMapping;
        frame.reliefShadows = manager.reliefShadows;
        frame.fastRuntimeLighting = manager.fastRuntimeLighting;
        frame.stochasticTerrainVariation = manager.stochasticTerrainVariation;
        frame.terrainMacroColorEnabled = manager.terrainMacroColorEnabled;
        frame.measurementGrid = manager.measurementGrid;
        frame.longRangeShadows = manager.longRangeShadows;
        frame.loadedRadius = manager.loadedRadius;
        frame.farRadius = manager.farRadius;
        frame.cellsX = manager.cellsX;
        frame.cellsY = manager.cellsY;
        frame.cellWidth = manager.cellWidth;
        frame.cellDepth = manager.cellDepth;
        frame.macroColorNear = manager.macroColorNear;
        frame.macroColorFar = manager.macroColorFar;
        frame.farCanopyDistance = manager.farCanopyDistance;
        frame.canopyRelief = manager.canopyRelief;
        frame.farRock = manager.GetFarRock();
        frame.macro = manager.GetMacroColorMap(provider);
        frame.distantPaintActive = frame.macro.paintTexture && manager.DistantPaintActive();
        frame.trails = manager.GetTrailGpuData(provider);
        frame.virtualTexture = manager.virtualTexture;
        frame.virtualTextureLevels = manager.virtualTextureLevels;
        frame.virtualTextureResolution = manager.virtualTextureResolution;
        frame.virtualTextureTexelMillimetres = manager.virtualTextureTexelMillimetres;
        if (manager.Owner) frame.origin = manager.Owner->transform.GetWorldPositionD();
        return frame;
    }
};

struct TerrainFrame
{
    std::vector<TerrainManagerFrame> managers;   // the scene's TerrainManager list order
    // The manager frame of `object` or its nearest ancestor with one
    // (GetComponentInParent<TerrainManager> over the snapshot).
    const TerrainManagerFrame* Find(const Engine::Core::Object* object) const
    {
        if (managers.empty()) return nullptr;
        for (const Engine::Core::Object* current = object; current; current = current->Parent)
            for (const auto& manager : managers)
                if (manager.owner == current) return &manager;
        return nullptr;
    }
};
}
