// Every building of a building archive assembled as the engine assembles it (AssembleBuilding),
// written as world-space placements: one JSON line per module (its mesh, position, yaw,
// stretch) and per kit door. tools/building_far_layer.py turns them into the object archive's
// far layers, so the far blocks draw each building's own kit modules at their last level and
// the look does not change when its cell loads and the BuildingAssembly takes over.
//
//   BuildingFarLayout <Assets path of a .buildings archive> <out.jsonl>
//
// Run from the repository root (asset paths resolve from Engine/Core). Sheared pieces
// (corner fillers, crown caps, roof triangles) carry a whole matrix and are left out: the far
// blocks place by position, yaw and stretch.

#include "Core/Components/Buildings/BuildingArchive.h"
#include "Core/Components/Buildings/BuildingAssembler.h"
#include "Core/Components/Buildings/BuildingAssembly.h"

#include <glm/glm.hpp>

#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <string>

using namespace Engine::Components;

namespace
{
std::string Quote(const std::string& text)
{
    std::string out = "\"";
    for (const char c : text)
    {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\"";
}
}

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        std::fprintf(stderr, "usage: BuildingFarLayout <buildings archive> <out.jsonl>\n");
        return 2;
    }
    const auto archive = BuildingArchive::Open(argv[1]);
    if (!archive)
    {
        std::fprintf(stderr, "cannot open %s\n", argv[1]);
        return 1;
    }
    std::ofstream out(argv[2], std::ios::binary);
    const auto& header = archive->GetHeader();
    const float spanX = float(header.cellsX) * header.cellWidth, spanZ = float(header.cellsY) * header.cellDepth;
    std::map<std::string, size_t> missingKits;
    size_t buildings = 0, modules = 0, doors = 0, sheared = 0;
    for (int cz = -header.extent; cz <= header.extent; ++cz)
        for (int cx = -header.extent; cx <= header.extent; ++cx)
        {
            std::vector<BuildingArchive::Record> records;
            if (!archive->ReadCell({cx, cz}, records)) continue;
            for (const auto& record : records)
            {
                BuildingAssembly assembly;
                assembly.Deserialize(record.building);
                std::string error;
                const auto kit = LoadBuildingKit(assembly.kitAsset, &error);
                if (!kit)
                {
                    ++missingKits[assembly.kitAsset];
                    continue;
                }
                ++buildings;
                const glm::vec3 origin(float(cx) * spanX + record.position.x, record.position.y,
                    float(cz) * spanZ + record.position.z);
                const float c = std::cos(record.yaw), s = std::sin(record.yaw);
                const auto world = [&](const glm::vec3& p) {
                    return origin + glm::vec3(c * p.x + s * p.z, p.y, -s * p.x + c * p.z);
                };
                const auto line = [&](const char* kind, const std::string& asset, const glm::vec3& p, float yaw,
                                      const glm::vec3& stretch) {
                    char buffer[256];
                    std::snprintf(buffer, sizeof(buffer),
                        ",\"bin\":%s,\"p\":[%.3f,%.3f,%.3f],\"yaw\":%.4f,\"stretch\":[%.4f,%.4f,%.4f]}\n",
                        Quote(record.name).c_str(), p.x, p.y, p.z, glm::degrees(yaw), stretch.x, stretch.y, stretch.z);
                    out << "{\"kind\":\"" << kind << "\",\"asset\":" << Quote(asset) << buffer;
                };
                for (const auto& placement : AssembleBuilding(*kit, assembly.Spec()))
                {
                    if (placement.hasMatrix) { ++sheared; continue; }
                    if (placement.role.rfind("interior.", 0) == 0 || placement.role.rfind("core.", 0) == 0) continue;
                    line("module", placement.mesh, world(placement.position), record.yaw + placement.yaw,
                        placement.scale);
                    ++modules;
                    if (const auto found = kit->doors.find(placement.mesh); found != kit->doors.end())
                        for (const auto& door : found->second)
                        {
                            const glm::vec3 local = door.position * placement.scale;
                            const float mc = std::cos(placement.yaw), ms = std::sin(placement.yaw);
                            const glm::vec3 inBuilding = placement.position +
                                glm::vec3(mc * local.x + ms * local.z, local.y, -ms * local.x + mc * local.z);
                            line("door", door.prefab, world(inBuilding), record.yaw + placement.yaw + door.yaw,
                                placement.scale);
                            ++doors;
                        }
                }
            }
        }
    std::printf("%zu buildings, %zu modules, %zu doors, %zu sheared pieces left out\n", buildings, modules, doors,
        sheared);
    for (const auto& [kit, count] : missingKits) std::printf("  no kit %s (%zu buildings)\n", kit.c_str(), count);
    return 0;
}
