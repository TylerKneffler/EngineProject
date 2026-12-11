#pragma once

#include "Core/Components/Buildings/BuildingFarMesh.h"

#include <cstdint>
#include <functional>
#include <map>
#include <string>

namespace Engine::Components
{
class BuildingArchive;

// Bakes the far meshes of every building of a building archive into a far-mesh cache: one file
// per archive cell, named as BuildingFarMeshes names it (BuildingFarMeshCellKey of its buildings'
// keys), so a run loads them instead of baking on first sight. Used by the BuildingFarMeshBake
// tool and by BuildingFarMeshes when a scene starts (the cache is not kept in git).
struct BuildingFarMeshArchiveBakeOptions
{
    std::string cache;            // resolved directory
    unsigned jobs = 1;            // worker threads
    bool force = false;           // bake every cell, even one whose file is there
    bool shell = false;           // also the facade shells (their own files)
    // Skip a cell only when its file holds the same keys (reads every file); otherwise its file
    // being there is enough (the name is the hash of the keys).
    bool checkContents = true;
    bool listStale = false;       // print the cache's cell files the archive no longer names
    bool pruneStale = false;      // delete them (only when every cell baked)
    // (cells done, cells in all, baked, skipped), every 50 cells.
    std::function<void(size_t, size_t, size_t, size_t)> progress;
};

struct BuildingFarMeshArchiveBakeResult
{
    size_t cells = 0, baked = 0, skipped = 0, failed = 0, buildings = 0, staleFiles = 0;
    size_t shellsBaked = 0, shellBuildings = 0;
    uint64_t bytes = 0, levelTriangles = 0, levelVertices = 0, shellTriangles = 0, shellVertices = 0;
    std::map<std::string, uint64_t> shellTrianglesByMaterial;
    double seconds = 0.0;
};

// `settings`: the levels' settings (BuildingFarMeshes::Settings()); its shell flag is ignored
// (options.shell bakes the shells).
BuildingFarMeshArchiveBakeResult BakeBuildingFarMeshArchive(const BuildingArchive& archive,
    const BuildingFarMeshSettings& settings, const BuildingFarMeshArchiveBakeOptions& options);
}
