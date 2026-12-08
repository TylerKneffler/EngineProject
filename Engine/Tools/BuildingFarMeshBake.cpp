// Bakes the far meshes (BuildingFarMesh, HLOD) of every building of a building archive into
// BuildingFarMeshes' cache, ahead of play: one file per archive cell, named as the runtime names
// it (BuildingFarMeshCellKey of its buildings' keys), so a run loads them instead of baking on
// first sight. Cells whose file is already there with the same keys are skipped.
//
//   BuildingFarMeshBake <.buildings archive> [--cache <dir>] [--jobs <n>] [--force]
//
// Settings are BuildingFarMeshes' defaults (a scene's component left at them); --cache is the
// component's cacheDirectory (default its default), e.g. Assets/Apocalypse/Terrain/Manhattan/FarBuildings. Run from the repository root (asset paths resolve
// from it). A cell a user edited in the editor (saved over the archive) bakes at runtime.

#include "Core/Components/Buildings/BuildingArchive.h"
#include "Core/Components/Buildings/BuildingAssembly.h"
#include "Core/Components/Buildings/BuildingFarMesh.h"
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
        std::fprintf(stderr, "usage: BuildingFarMeshBake <buildings archive> [--cache <dir>] [--jobs <n>] [--force] [--stale | --prune]\n"
            "  --stale lists the cache's cell files the archive no longer names, --prune deletes them\n");
        return 2;
    }
    Engine::Serialization::SceneSerializer::EnsureBuiltinsRegistered();
    const BuildingFarMeshes defaults;
    std::string cache = defaults.cacheDirectory;
    unsigned jobs = std::max(1u, std::thread::hardware_concurrency() > 2 ? std::thread::hardware_concurrency() - 2 : 1u);
    bool force = false, stale = false, prune = false;
    for (int i = 2; i < argc; ++i)
    {
        if (!std::strcmp(argv[i], "--cache") && i + 1 < argc) cache = argv[++i];
        else if (!std::strcmp(argv[i], "--jobs") && i + 1 < argc) jobs = unsigned(std::max(1, std::atoi(argv[++i])));
        else if (!std::strcmp(argv[i], "--force")) force = true;
        else if (!std::strcmp(argv[i], "--stale")) stale = true;
        else if (!std::strcmp(argv[i], "--prune")) prune = true;
        else { std::fprintf(stderr, "unknown argument %s\n", argv[i]); return 2; }
    }
    // Asset paths as the scene writes them (Assets/...) resolve to the checkout's assets.
    if (cache.rfind("Assets/", 0) == 0) cache = (std::filesystem::path(ENGINE_ASSETS_PATH) / cache.substr(7)).generic_string();
    const auto archive = BuildingArchive::Open(Mesh::ResolveFilePath(argv[1]));
    if (!archive) { std::fprintf(stderr, "cannot open %s\n", argv[1]); return 1; }
    const BuildingFarMeshSettings settings = defaults.Settings();
    const auto& header = archive->GetHeader();
    std::vector<BuildingArchive::Cell> cells;
    for (int z = -header.extent; z <= header.extent; ++z)
        for (int x = -header.extent; x <= header.extent; ++x) cells.push_back({x, z});

    std::atomic<size_t> next{0}, done{0}, baked{0}, skipped{0}, failed{0}, buildings{0};
    std::atomic<uint64_t> bytes{0};
    std::mutex printing;
    std::set<std::string> current;   // the cell files the archive names
    const auto start = std::chrono::steady_clock::now();
    const auto work = [&] {
        for (size_t index = next++; index < cells.size(); index = next++)
        {
            std::vector<BuildingArchive::Record> records;
            if (!archive->ReadCell(cells[index], records) || records.empty()) { ++done; continue; }
            // The cell's buildings by key, as BuildingFarMeshes stores them.
            std::vector<std::pair<uint64_t, size_t>> order;
            std::vector<BuildingAssembly> assemblies(records.size());
            for (size_t i = 0; i < records.size(); ++i)
            {
                assemblies[i].Deserialize(records[i].building);
                order.emplace_back(BuildingFarMeshKey(assemblies[i], settings), i);
            }
            std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            BuildingFarMeshCell cell;
            for (const auto& entry : order) cell.keys.push_back(entry.first);
            const std::string path = BuildingFarMeshCellPath(cache, BuildingFarMeshCellKey(cell.keys));
            {
                std::lock_guard<std::mutex> lock(printing);
                current.insert(std::filesystem::path(path).lexically_normal().generic_string());
            }
            BuildingFarMeshCell existing;
            if (!force && ReadBuildingFarMeshCell(path, existing) && existing.keys == cell.keys) { ++skipped; ++done; continue; }
            cell.buildings.resize(order.size());
            for (size_t i = 0; i < order.size(); ++i)
            {
                std::string error;
                if (!BakeBuildingFarMesh(assemblies[order[i].second], settings, cell.buildings[i], error))
                    cell.buildings[i] = {};
            }
            buildings += records.size();
            if (!WriteBuildingFarMeshCell(path, cell)) { ++failed; ++done; continue; }
            std::error_code error;
            bytes += uint64_t(std::filesystem::file_size(path, error));
            ++baked;
            const size_t finished = ++done;
            if (finished % 50 == 0)
            {
                const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                std::lock_guard<std::mutex> lock(printing);
                std::printf("%zu/%zu cells (%zu baked, %zu skipped), %.0f s, %.1f MB\n", finished, cells.size(),
                    size_t(baked), size_t(skipped), seconds, double(bytes) / 1048576.0);
                std::fflush(stdout);
            }
        }
    };
    std::vector<std::thread> threads;
    for (unsigned i = 0; i < jobs; ++i) threads.emplace_back(work);
    for (auto& thread : threads) thread.join();
    // Cell files from earlier bakes the archive no longer names (a changed building changes its
    // cell's key, and so its file): listed, or deleted (only when every cell baked).
    if (stale || prune)
    {
        size_t count = 0;
        std::error_code error;
        for (const auto& entry : std::filesystem::directory_iterator(cache, error))
        {
            if (entry.path().extension() != ".farmesh") continue;
            const std::string path = entry.path().lexically_normal().generic_string();
            if (current.count(path)) continue;
            ++count;
            if (stale) std::printf("stale %s\n", path.c_str());
            if (prune && !failed) std::filesystem::remove(entry.path(), error);
        }
        std::printf("%zu stale cell files%s\n", count, prune && !failed ? " deleted" : "");
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::printf("done: %zu cells baked (%zu buildings, %.1f MB), %zu skipped, %zu failed, %.0f s, into %s\n",
        size_t(baked), size_t(buildings), double(bytes) / 1048576.0, size_t(skipped), size_t(failed), seconds, cache.c_str());
    return failed ? 1 : 0;
}
