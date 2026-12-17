#include "pch.h"
#include "Editor/Tools/Bake/TreeCoverage.h"

#include "Editor/State/EditorStateSupport.h"
#include "Editor/Tools/Bake/BakeContext.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <map>
#include <numeric>
#include <set>
#include <stdexcept>

namespace Engine::Editor::Bake
{
namespace fs = std::filesystem;
using Engine::Serialization::JsonValue;

namespace
{
constexpr double PixelsPerMetre = 8.;

// A part as one level draws it.
struct LevelPart
{
    std::string asset;
    MeshFile mesh;
    Surface surface;        // in the prefab's frame
    glm::dmat4 toRoot{ 1. };
    bool masked = false;
};

std::vector<LevelPart> PartsAt(Context& context, const std::string& prefab, int level)
{
    std::vector<LevelPart> parts;
    for (const PrefabPart& source : PrefabDocument(Context::Find(prefab)).Parts())
    {
        LevelPart part;
        part.asset = source.MeshAt(level);
        // Baked stand-ins are matched as they are baked.
        if (part.asset.empty() || part.asset.find("Cards.mesh") != std::string::npos || part.asset.find("Impostor") != std::string::npos) continue;
        const JsonValue material = Context::ReadMaterial(source.MaterialAt(level));
        part.masked = material["alphaMode"].AsString() == "Mask";
        part.mesh = Context::ReadMesh(Context::Find(part.asset));
        part.toRoot = source.toRoot;
        part.surface = Placed(context.MakeSurface(part.mesh, material), part.toRoot);
        parts.push_back(std::move(part));
    }
    return parts;
}

std::vector<Surface> SurfacesOf(const std::vector<LevelPart>& parts)
{
    std::vector<Surface> surfaces;
    for (const LevelPart& part : parts) surfaces.push_back(part.surface);
    return surfaces;
}

// Square metres the surfaces cover, summed over four sides and above.
double CoveredArea(const std::vector<Surface>& surfaces, const glm::dvec3& center, double radius)
{
    const int pixels = int(2. * radius * PixelsPerMetre) + 4;
    std::atomic<double> total{ 0. };
    Parallel(5, [&](int index)
    {
        const double turn = index * 1.5707963267948966 + .3;
        View view = index < 4 ? LookAlong({ std::cos(turn), 0., std::sin(turn) }, { 0., 1., 0. })
            : LookAlong({ 0., 1., 0. }, { 0., 0., -1. });
        view.low = { glm::dot(center, view.right) - radius, glm::dot(center, view.up) - radius };
        view.scale = PixelsPerMetre;
        view.width = view.height = pixels;
        const double area = CoveredShare(surfaces, view) * pixels * pixels / (PixelsPerMetre * PixelsPerMetre);
        for (double before = total; !total.compare_exchange_weak(before, before + area);) {}
    });
    return total;
}

// The piece each vertex belongs to: the vertices its triangles connect.
std::vector<uint32_t> Pieces(const MeshFile& mesh)
{
    std::vector<uint32_t> parent(mesh.vertices.size());
    std::iota(parent.begin(), parent.end(), 0u);
    const auto find = [&](uint32_t vertex)
    {
        while (parent[vertex] != vertex) vertex = parent[vertex] = parent[parent[vertex]];
        return vertex;
    };
    for (const glm::uvec3& triangle : mesh.Triangles())
    {
        const uint32_t root = find(triangle.x);
        parent[find(triangle.y)] = root;
        parent[find(triangle.z)] = root;
    }
    for (uint32_t vertex = 0; vertex < parent.size(); ++vertex) parent[vertex] = find(vertex);
    return parent;
}

void ScalePieces(MeshFile& mesh, const MeshFile& original, const std::vector<uint32_t>& pieces, double factor)
{
    std::vector<glm::dvec4> centers(pieces.size(), glm::dvec4(0.));
    const auto position = [&](size_t index) { const float* p = original.vertices[index].pos; return glm::dvec3(p[0], p[1], p[2]); };
    for (size_t index = 0; index < pieces.size(); ++index) centers[pieces[index]] += glm::dvec4(position(index), 1.);
    for (size_t index = 0; index < pieces.size(); ++index)
    {
        const glm::dvec3 center = glm::dvec3(centers[pieces[index]]) / centers[pieces[index]].w;
        const glm::dvec3 scaled = center + (position(index) - center) * factor;
        for (int axis = 0; axis < 3; ++axis) mesh.vertices[index].pos[axis] = float(scaled[axis]);
    }
}

void Reposition(LevelPart& part)
{
    auto vertices = std::make_shared<SurfaceVertices>(*part.surface.vertices);
    for (size_t index = 0; index < vertices->positions.size(); ++index)
    {
        const float* p = part.mesh.vertices[index].pos;
        vertices->positions[index] = glm::dvec3(part.toRoot * glm::dvec4(p[0], p[1], p[2], 1.));
    }
    part.surface.vertices = std::move(vertices);
}

double Rounded(double value, double steps) { return std::round(value * steps) / steps; }
}

std::string MeasureTreeCrowns(Context& context, const std::vector<std::string>& prefabs, const std::string& table)
{
    const fs::path folder = fs::path(table).parent_path();
    // Sorted, so that measuring again changes only what changed.
    std::map<std::string, JsonValue> crowns;
    if (Context::Exists(table))
    {
        const JsonValue old = Engine::Serialization::JsonParseFile(Context::Find(table).string());
        const JsonValue& entries = old["crowns"];
        for (size_t index = 0; index < entries.ObjectSize(); ++index)
            if (Context::Exists((folder / (entries.ObjectKey(index) + ".prefab")).generic_string()))
                crowns[entries.ObjectKey(index)] = entries.ObjectValue(index);
    }
    size_t measured = 0;
    for (size_t index = 0; index < prefabs.size(); ++index)
    {
        context.Check();
        context.Report(float(index) / float(prefabs.size()), prefabs[index]);
        const std::string key = fs::path(prefabs[index]).lexically_relative(folder).replace_extension().generic_string();
        if (key.empty() || key.rfind("..", 0) == 0)
            throw std::runtime_error(prefabs[index] + " is not below the table's folder " + folder.generic_string() + ", whose paths name its trees.");
        const auto parts = PartsAt(context, prefabs[index], 0);
        if (parts.empty()) continue;
        const bool leafy = std::any_of(parts.begin(), parts.end(), [](const LevelPart& part) { return part.masked; });
        std::vector<double> distances;
        double extent = 0.;
        for (const LevelPart& part : parts)
            for (const auto& position : part.surface.vertices->positions)
            {
                const double distance = std::hypot(position.x, position.z);
                extent = std::max(extent, distance);
                if (part.masked || !leafy) distances.push_back(distance);
            }
        if (distances.empty()) continue;
        std::sort(distances.begin(), distances.end());
        const double at = .95 * double(distances.size() - 1);
        const size_t below = size_t(at), above = std::min(below + 1, distances.size() - 1);
        const double radius = distances[below] + (distances[above] - distances[below]) * (at - double(below));
        extent += 1.;
        View view = LookAlong({ 0., 1., 0. }, { 0., 0., -1. });
        view.low = { -extent, -extent };
        view.scale = PixelsPerMetre;
        view.width = view.height = int(2. * extent * PixelsPerMetre) + 4;
        const double area = CoveredShare(SurfacesOf(parts), view) * view.width * view.height / (PixelsPerMetre * PixelsPerMetre);
        JsonValue entry = JsonValue::MakeObject();
        entry.Set("radius", JsonValue(Rounded(radius, 100.))).Set("area", JsonValue(Rounded(area, 10.)));
        crowns[key] = std::move(entry);
        ++measured;
        char text[256];
        std::snprintf(text, sizeof(text), "%s: radius %.2f m, covers %.1f m2 from above", key.c_str(), radius, area);
        context.Log(text);
    }
    if (!measured) throw std::runtime_error("These prefabs have no tree to measure.");
    JsonValue entries = JsonValue::MakeObject();
    for (auto& [key, entry] : crowns) entries.Set(key, std::move(entry));
    JsonValue document = JsonValue::MakeObject();
    document.Set("description", JsonValue("Crown radius (m) and leaf area seen from above (m^2) per tree at scale 1, from LOD0 "
        "('engine foliage measure-crowns'). TerrainManager reads it for the far canopy (canopyCrownTable)."));
    document.Set("crowns", std::move(entries));
    const fs::path file = Context::Exists(table) ? Context::Find(table) : fs::path(StateSupport::AssetFileToWrite(table));
    context.WriteJson(file, document);
    return std::to_string(measured) + " tree crowns measured into " + table + " (" + std::to_string(crowns.size()) + " in all).";
}

std::string MatchLevelCoverage(Context& context, const std::vector<std::string>& prefabs, const LevelCoverageSettings& settings)
{
    size_t changed = 0, matching = 0;
    for (size_t index = 0; index < prefabs.size(); ++index)
    {
        context.Check();
        context.Report(float(index) / float(prefabs.size()), prefabs[index]);
        const std::string name = fs::path(prefabs[index]).stem().string();
        const auto base = PartsAt(context, prefabs[index], 0);
        if (base.empty()) continue;
        std::set<std::string> shared;
        for (const LevelPart& part : base) shared.insert(part.asset);
        const Bounds bounds = BoundsOf(SurfacesOf(base));
        const double radius = bounds.radius * 1.1;
        const double target = CoveredArea(SurfacesOf(base), bounds.Center(), radius);
        for (const int level : { 1, 2 })
        {
            auto parts = PartsAt(context, prefabs[index], level);
            struct Leaves { size_t part; MeshFile original; std::vector<uint32_t> pieces; };
            std::vector<Leaves> leaves;
            for (size_t part = 0; part < parts.size(); ++part)
                if (parts[part].masked && !shared.count(parts[part].asset))
                    leaves.push_back({ part, parts[part].mesh, Pieces(parts[part].mesh) });
            if (leaves.empty() || target <= 0.) continue;
            const double before = CoveredArea(SurfacesOf(parts), bounds.Center(), radius);
            double factor = 1., after = before;
            // Coverage grows about as the square of the scale.
            for (int step = 0; step < 4 && std::abs(after / target - 1.) > settings.tolerance; ++step)
            {
                context.Check();
                factor *= std::sqrt(target / std::max(after, 1e-6));
                for (const Leaves& leaf : leaves)
                {
                    ScalePieces(parts[leaf.part].mesh, leaf.original, leaf.pieces, factor);
                    Reposition(parts[leaf.part]);
                }
                after = CoveredArea(SurfacesOf(parts), bounds.Center(), radius);
            }
            char text[256];
            std::snprintf(text, sizeof(text), factor == 1. ? "%s LOD%d covers %.1f %% of LOD0"
                : "%s LOD%d: %.1f %% -> %.1f %% of LOD0 (cards x%.3f)", name.c_str(), level, before / target * 100., after / target * 100., factor);
            context.Log(text);
            if (factor == 1.) { ++matching; continue; }
            ++changed;
            if (!settings.dryRun)
                for (const Leaves& leaf : leaves) context.WriteMesh(Context::Find(parts[leaf.part].asset), parts[leaf.part].mesh);
        }
    }
    return std::to_string(changed) + (settings.dryRun ? " levels would be" : " levels were") + " matched to LOD0's coverage, " +
        std::to_string(matching) + " match already.";
}
}
