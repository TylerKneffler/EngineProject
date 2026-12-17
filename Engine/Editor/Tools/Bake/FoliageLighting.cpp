#include "pch.h"
#include "Editor/Tools/Bake/FoliageLighting.h"

#include "Editor/Tools/Bake/BakeContext.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <random>

namespace Engine::Editor::Bake
{
namespace
{
constexpr float BakedMark = 4.f;

struct Lobe { glm::dvec3 center{ 0. }, radius{ 1. }; };

size_t Nearest(const glm::dvec3& point, const std::vector<Lobe>& lobes)
{
    size_t best = 0;
    double distance = std::numeric_limits<double>::max();
    for (size_t index = 0; index < lobes.size(); ++index)
    {
        const glm::dvec3 offset = point - lobes[index].center;
        if (const double squared = glm::dot(offset, offset); squared < distance) { distance = squared; best = index; }
    }
    return best;
}

std::vector<Lobe> FitCrown(const MeshFile& mesh, const FoliageLightingSettings& settings)
{
    std::vector<glm::dvec3> points;
    glm::dvec3 low(std::numeric_limits<double>::max()), high = -low;
    for (const auto& vertex : mesh.vertices)
    {
        points.emplace_back(vertex.pos[0], vertex.pos[1], vertex.pos[2]);
        low = glm::min(low, points.back());
        high = glm::max(high, points.back());
    }
    const double extent = std::max({ high.x - low.x, high.y - low.y, high.z - low.z });
    const int count = std::clamp(int(std::lround(extent / std::max(settings.lobeSize, .1f))), 1, std::max(settings.maximumLobes, 1));
    // A few thousand vertices say where the leaves are.
    std::mt19937 random(7);
    const size_t samples = std::min<size_t>(points.size(), 6000);
    for (size_t index = 0; index < samples; ++index) std::swap(points[index], points[index + random() % (points.size() - index)]);
    points.resize(samples);
    // Each lobe starts at the point furthest from the ones before.
    std::vector<Lobe> lobes{ { points.front() } };
    while (int(lobes.size()) < count)
    {
        const auto distance = [&](const glm::dvec3& point) { return glm::length(point - lobes[Nearest(point, lobes)].center); };
        lobes.push_back({ *std::max_element(points.begin(), points.end(),
            [&](const glm::dvec3& a, const glm::dvec3& b) { return distance(a) < distance(b); }) });
    }
    for (int step = 0; step <= 25; ++step)
    {
        std::vector<glm::dvec3> sum(lobes.size(), glm::dvec3(0.)), squares(lobes.size(), glm::dvec3(0.));
        std::vector<size_t> members(lobes.size(), 0);
        for (const auto& point : points)
        {
            const size_t lobe = Nearest(point, lobes);
            sum[lobe] += point;
            squares[lobe] += point * point;
            ++members[lobe];
        }
        for (size_t index = 0; index < lobes.size(); ++index)
        {
            const glm::dvec3 mean = members[index] ? sum[index] / double(members[index]) : lobes[index].center;
            if (step < 25) { lobes[index].center = mean; continue; }
            const glm::dvec3 spread = members[index] ? glm::sqrt(glm::max(squares[index] / double(members[index]) - mean * mean, glm::dvec3(0.))) : glm::dvec3(0.);
            lobes[index].radius = members[index] > 3 ? glm::max(1.75 * spread, glm::dvec3(std::max(extent * .08, .15))) : glm::dvec3(extent * .3);
        }
    }
    return lobes;
}

struct Lit { double lowest = 1., highest = 0., mean = 0., inside = 0.; };

Lit Light(MeshFile& mesh, const std::vector<Lobe>& lobes, const FoliageLightingSettings& settings)
{
    glm::dvec3 middle(0.);
    for (const Lobe& lobe : lobes) middle += lobe.center / double(lobes.size());
    Lit lit;
    for (auto& vertex : mesh.vertices)
    {
        const glm::dvec3 position(vertex.pos[0], vertex.pos[1], vertex.pos[2]);
        double field = 0.;
        glm::dvec3 gradient(0.);
        for (const Lobe& lobe : lobes)
        {
            const glm::dvec3 offset = (position - lobe.center) / lobe.radius;
            const double weight = std::exp(-glm::dot(offset, offset));
            field += weight;
            gradient += weight * offset / lobe.radius;
        }
        const double steep = glm::length(gradient);
        const glm::dvec3 out = steep > 1e-6 ? gradient / steep : (position - middle) / std::max(glm::length(position - middle), 1e-6);
        const double depth = std::clamp(1. + std::log(std::max(field, 1e-12)), 0., 1.);
        // Darker inside, and less sky on the underside of the crown.
        const double shell = 1. - (1. - settings.minimumOcclusion) * std::pow(depth, .85);
        const double occlusion = std::clamp(shell * (.4 + .6 * (.5 + .5 * out.y)), settings.minimumOcclusion * .8, 1.);

        glm::dvec3 card(vertex.normal[0], vertex.normal[1], vertex.normal[2]);
        card /= std::max(glm::length(card), 1e-9);
        const bool flip = glm::dot(card, out) < 0.;
        if (flip) { card = -card; vertex.tangent[3] = -vertex.tangent[3]; }
        glm::dvec3 bent = (1. - settings.crownBend) * card + double(settings.crownBend) * out;
        bent /= std::max(glm::length(bent), 1e-9);
        glm::dvec3 tangent(vertex.tangent[0], vertex.tangent[1], vertex.tangent[2]);
        tangent -= bent * glm::dot(tangent, bent);
        const double length = glm::length(tangent);
        for (int axis = 0; axis < 3; ++axis)
        {
            vertex.normal[axis] = float(bent[axis]);
            if (length > 1e-6) vertex.tangent[axis] = float(tangent[axis] / length);
        }
        vertex.uv1[0] = float(occlusion);
        vertex.uv1[1] = BakedMark + float(depth);
        lit.lowest = std::min(lit.lowest, occlusion);
        lit.highest = std::max(lit.highest, occlusion);
        lit.mean += occlusion / double(mesh.vertices.size());
        lit.inside += (depth > .5 ? 1. : 0.) / double(mesh.vertices.size());
    }
    return lit;
}

bool IsLit(const MeshFile& mesh)
{
    return std::all_of(mesh.vertices.begin(), mesh.vertices.end(), [](const auto& vertex) { return vertex.uv1[1] >= BakedMark - .5f; });
}

bool EndsWith(const std::string& text, const std::string& end)
{
    return text.size() >= end.size() && text.compare(text.size() - end.size(), end.size(), end) == 0;
}
}

std::string BakeFoliageLighting(Context& context, const std::vector<std::string>& prefabs, const FoliageLightingSettings& settings)
{
    std::map<std::string, std::vector<std::string>> chains;     // the leaf mesh, its levels
    for (const std::string& prefab : prefabs)
        for (const PrefabPart& part : PrefabDocument(Context::Find(prefab)).Parts())
        {
            if (Context::ReadMaterial(part.baseMaterial)["alphaMode"].AsString() != "Mask" || chains.count(part.baseMesh)) continue;
            auto& levels = chains[part.baseMesh];
            // Card crowns carry baked normals of their own.
            for (const std::string& level : part.lodMeshes)
                if (!level.empty() && !EndsWith(level, "Cards.mesh") && level != part.baseMesh) levels.push_back(level);
        }
    size_t written = 0, skipped = 0, index = 0;
    for (const auto& [base, levels] : chains)
    {
        context.Check();
        context.Report(float(index++) / float(chains.size()), base);
        std::vector<std::string> assets{ base };
        assets.insert(assets.end(), levels.begin(), levels.end());
        std::vector<Lobe> lobes;
        for (const std::string& asset : assets)
        {
            const auto file = Context::Find(asset);
            MeshFile mesh = Context::ReadMesh(file);
            if (mesh.vertices.empty() || IsLit(mesh)) { ++skipped; continue; }
            // The lighting leaves positions alone: LOD0 gives the crown also when it has its own already.
            if (lobes.empty()) lobes = FitCrown(asset == base ? mesh : Context::ReadMesh(Context::Find(base)), settings);
            const Lit lit = Light(mesh, lobes, settings);
            if (!settings.dryRun) context.WriteMesh(file, mesh);
            char text[512];
            std::snprintf(text, sizeof(text), "%s: %zu vertices, %zu lobes, occlusion %.2f to %.2f (mean %.2f), %.0f %% deep inside",
                asset.c_str(), mesh.vertices.size(), lobes.size(), lit.lowest, lit.highest, lit.mean, lit.inside * 100.);
            context.Log(text);
            ++written;
        }
    }
    return std::to_string(written) + (settings.dryRun ? " leaf meshes would get" : " leaf meshes got") + " crown lighting, " +
        std::to_string(skipped) + " have it already.";
}
}
