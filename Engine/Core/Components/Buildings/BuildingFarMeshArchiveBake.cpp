#include "Core/Components/Buildings/BuildingFarMeshArchiveBake.h"

#include "Core/Components/Buildings/BuildingArchive.h"
#include "Core/Components/Buildings/BuildingAssembly.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

namespace Engine::Components
{
BuildingFarMeshArchiveBakeResult BakeBuildingFarMeshArchive(const BuildingArchive& archive,
    const BuildingFarMeshSettings& levelSettings, const BuildingFarMeshArchiveBakeOptions& options)
{
    BuildingFarMeshSettings settings = levelSettings;
    settings.shell.enabled = false;   // the levels' files hold no shell
    BuildingFarMeshSettings shellSettings = settings;
    shellSettings.shell.enabled = true;
    const std::string& cache = options.cache;
    std::error_code error;
    std::filesystem::create_directories(cache, error);

    const auto& header = archive.GetHeader();
    std::vector<BuildingArchive::Cell> cells;
    for (int z = -header.extent; z <= header.extent; ++z)
        for (int x = -header.extent; x <= header.extent; ++x) cells.push_back({x, z});

    std::atomic<size_t> next{0}, done{0}, baked{0}, skipped{0}, failed{0}, buildings{0}, shellsBaked{0}, shellBuildings{0};
    std::atomic<uint64_t> levelTriangles{0}, shellTriangles{0}, levelVertices{0}, shellVertices{0}, bytes{0};
    const auto count = [](const BuildingFarMeshLevel& level, std::atomic<uint64_t>& triangles, std::atomic<uint64_t>& vertices) {
        triangles += level.Triangles();
        uint64_t n = level.vertices.size();
        for (const auto& surface : level.surfaces) n += surface.vertices.size();
        vertices += n;
    };
    std::mutex lock;
    std::map<std::string, uint64_t> byMaterial;
    std::set<std::string> current;   // the cell files the archive names
    const auto start = std::chrono::steady_clock::now();
    const auto work = [&] {
        for (size_t index = next++; index < cells.size(); index = next++)
        {
            std::vector<BuildingArchive::Record> records;
            if (!archive.ReadCell(cells[index], records) || records.empty()) { ++done; continue; }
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
                std::lock_guard<std::mutex> guard(lock);
                current.insert(std::filesystem::path(path).lexically_normal().generic_string());
            }
            // The shells (a file of their own, in the levels' order).
            bool cellFailed = false;
            if (options.shell)
            {
                std::vector<uint64_t> shellKeys;
                for (const auto& entry : order) shellKeys.push_back(BuildingFarShellKey(assemblies[entry.second], shellSettings));
                const std::string shellPath = BuildingFarShellCellPath(cache, shellKeys);
                {
                    std::lock_guard<std::mutex> guard(lock);
                    current.insert(std::filesystem::path(shellPath).lexically_normal().generic_string());
                }
                BuildingFarMeshCell shells;
                std::error_code missing;
                const bool there = options.force ? false : options.checkContents ?
                    ReadBuildingFarShellCell(cache, shellKeys, shells) : std::filesystem::exists(shellPath, missing);
                if (!there)
                {
                    shells = {};
                    shells.keys = shellKeys;
                    for (const auto& entry : order)
                        shells.buildings.push_back(BakeBuildingFarShellMesh(assemblies[entry.second], shellSettings));
                    if (WriteBuildingFarShellCell(cache, shells)) ++shellsBaked;
                    else cellFailed = true;
                }
                for (const auto& building : shells.buildings)
                    if (!building.levels.empty())
                    {
                        count(building.levels[0], shellTriangles, shellVertices);
                        ++shellBuildings;
                        std::lock_guard<std::mutex> guard(lock);
                        byMaterial["(opaque, vertex colours)"] += building.levels[0].indices.size() / 3;
                        for (const auto& surface : building.levels[0].surfaces) byMaterial[surface.material] += surface.indices.size() / 3;
                    }
            }
            if (!options.force)
            {
                BuildingFarMeshCell existing;
                std::error_code missing;
                const bool there = options.checkContents ?
                    ReadBuildingFarMeshCell(path, existing) && existing.keys == cell.keys :
                    std::filesystem::exists(path, missing);
                if (there)
                {
                    if (options.shell)
                        for (const auto& building : existing.buildings)
                            if (!building.levels.empty()) count(building.levels.back(), levelTriangles, levelVertices);
                    ++skipped; failed += cellFailed; ++done; continue;
                }
            }
            cell.buildings.resize(order.size());
            for (size_t i = 0; i < order.size(); ++i)
            {
                std::string bakeError;
                if (!BakeBuildingFarMesh(assemblies[order[i].second], settings, cell.buildings[i], bakeError))
                    cell.buildings[i] = {};
                if (options.shell && !cell.buildings[i].levels.empty())
                    count(cell.buildings[i].levels.back(), levelTriangles, levelVertices);
            }
            buildings += records.size();
            if (!WriteBuildingFarMeshCell(path, cell) || cellFailed) { ++failed; ++done; continue; }
            std::error_code sizeError;
            bytes += uint64_t(std::filesystem::file_size(path, sizeError));
            ++baked;
            const size_t finished = ++done;
            if (finished % 50 == 0 && options.progress)
            {
                std::lock_guard<std::mutex> guard(lock);
                options.progress(finished, cells.size(), size_t(baked), size_t(skipped));
            }
        }
    };
    std::vector<std::thread> threads;
    for (unsigned i = 0; i < std::max(1u, options.jobs); ++i) threads.emplace_back(work);
    for (auto& thread : threads) thread.join();

    BuildingFarMeshArchiveBakeResult result;
    // Cell files from earlier bakes the archive no longer names (a changed building changes its
    // cell's key, and so its file): listed, or deleted (only when every cell baked).
    if (options.listStale || options.pruneStale)
    {
        for (const auto& entry : std::filesystem::directory_iterator(cache, error))
        {
            if (entry.path().extension() != ".farmesh") continue;
            const std::string path = entry.path().lexically_normal().generic_string();
            if (current.count(path)) continue;
            ++result.staleFiles;
            if (options.listStale) std::printf("stale %s\n", path.c_str());
            std::error_code removeError;
            if (options.pruneStale && !failed) std::filesystem::remove(entry.path(), removeError);
        }
    }
    result.cells = cells.size();
    result.baked = baked; result.skipped = skipped; result.failed = failed; result.buildings = buildings;
    result.shellsBaked = shellsBaked; result.shellBuildings = shellBuildings;
    result.bytes = bytes; result.levelTriangles = levelTriangles; result.levelVertices = levelVertices;
    result.shellTriangles = shellTriangles; result.shellVertices = shellVertices;
    result.shellTrianglesByMaterial = std::move(byMaterial);
    result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    return result;
}
}
