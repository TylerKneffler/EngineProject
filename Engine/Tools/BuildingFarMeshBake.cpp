// Bakes the far meshes (BuildingFarMesh, HLOD) of every building of a building archive into
// BuildingFarMeshes' cache, ahead of play: one file per archive cell, named as the runtime names
// it (BuildingFarMeshCellKey of its buildings' keys), so a run loads them instead of baking on
// first sight. Cells whose file is already there with the same keys are skipped.
//
//   BuildingFarMeshBake <.buildings archive> [--cache <dir>] [--jobs <n>] [--force] [--shell]
//
// --shell also bakes the facade shells (BuildingFarMeshes::shellLevel) into files of their own
// beside the levels' (BuildingFarShellCellPath); the level files stay as they are.
//
// Settings are BuildingFarMeshes' defaults (a scene's component left at them); --cache is the
// component's cacheDirectory (default its default), e.g. Assets/Apocalypse/Terrain/Manhattan/FarBuildings. Run from the repository root (asset paths resolve
// from it). A cell a user edited in the editor (saved over the archive) bakes at runtime. A scene
// bakes the same on start when its archive changed (BuildingFarMeshes::rebuildOnStart); this tool
// is for baking ahead (--force, --shell, --stale, --prune).

#include "Core/Components/Buildings/BuildingArchive.h"
#include "Core/Components/Buildings/BuildingAssembly.h"
#include "Core/Components/Buildings/BuildingFarMesh.h"
#include "Core/Components/Buildings/BuildingFarMeshArchiveBake.h"
#include "Core/Components/Buildings/BuildingFarMeshes.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Serialization/SceneSerializer.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace Engine::Components;

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: BuildingFarMeshBake <buildings archive> [--cache <dir>] [--jobs <n>] [--force] [--shell] [--stale | --prune]\n"
            "  --shell also bakes the facade shells (their own files)\n"
            "  --stale lists the cache's cell files the archive no longer names, --prune deletes them\n");
        return 2;
    }
    Engine::Serialization::SceneSerializer::EnsureBuiltinsRegistered();
    const BuildingFarMeshes defaults;
    std::string cache = defaults.cacheDirectory;
    unsigned jobs = std::max(1u, std::thread::hardware_concurrency() > 2 ? std::thread::hardware_concurrency() - 2 : 1u);
    bool force = false, stale = false, prune = false, shell = false;
    for (int i = 2; i < argc; ++i)
    {
        if (!std::strcmp(argv[i], "--cache") && i + 1 < argc) cache = argv[++i];
        else if (!std::strcmp(argv[i], "--jobs") && i + 1 < argc) jobs = unsigned(std::max(1, std::atoi(argv[++i])));
        else if (!std::strcmp(argv[i], "--force")) force = true;
        else if (!std::strcmp(argv[i], "--stale")) stale = true;
        else if (!std::strcmp(argv[i], "--prune")) prune = true;
        else if (!std::strcmp(argv[i], "--shell")) shell = true;
        else { std::fprintf(stderr, "unknown argument %s\n", argv[i]); return 2; }
    }
    // Asset paths as the scene writes them (Assets/...) resolve to the checkout's assets.
    if (cache.rfind("Assets/", 0) == 0) cache = (std::filesystem::path(ENGINE_ASSETS_PATH) / cache.substr(7)).generic_string();
    const auto archive = BuildingArchive::Open(Mesh::ResolveFilePath(argv[1]));
    if (!archive) { std::fprintf(stderr, "cannot open %s\n", argv[1]); return 1; }
    BuildingFarMeshArchiveBakeOptions options;
    options.cache = cache;
    options.jobs = jobs;
    options.force = force;
    options.shell = shell;
    options.checkContents = true;
    options.listStale = stale;
    options.pruneStale = prune;
    options.progress = [](size_t finished, size_t total, size_t baked, size_t skipped) {
        std::printf("%zu/%zu cells (%zu baked, %zu skipped)\n", finished, total, baked, skipped);
        std::fflush(stdout);
    };
    const auto result = BakeBuildingFarMeshArchive(*archive, defaults.Settings(), options);
    if (stale || prune)
        std::printf("%zu stale cell files%s\n", result.staleFiles, prune && !result.failed ? " deleted" : "");
    std::printf("done: %zu cells baked (%zu buildings, %.1f MB), %zu skipped, %zu failed, %.0f s, into %s\n",
        result.baked, result.buildings, double(result.bytes) / 1048576.0, result.skipped, result.failed, result.seconds,
        cache.c_str());
    if (shell)
        std::printf("shells: %zu cells baked, %zu buildings with one; shells %.2f M triangles %.2f M vertices, "
            "level 2 %.2f M triangles %.2f M vertices\n", result.shellsBaked, result.shellBuildings,
            double(result.shellTriangles) / 1e6, double(result.shellVertices) / 1e6, double(result.levelTriangles) / 1e6,
            double(result.levelVertices) / 1e6);
    for (const auto& [material, triangles] : result.shellTrianglesByMaterial)
        std::printf("  shell %s: %.2f M triangles\n", material.c_str(), double(triangles) / 1e6);
    return result.failed ? 1 : 0;
}
