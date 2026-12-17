#include "pch.h"
#include "Editor/Tools/Bake/ImpostorBaker.h"

#include "Editor/State/EditorStateSupport.h"
#include "Editor/Tools/Bake/BakeContext.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <stdexcept>

namespace Engine::Editor::Bake
{
// The view directions the vertex shader decodes.
namespace Shader
{
using namespace glm;
using float2 = glm::vec2;
using float3 = glm::vec3;
using uint = unsigned;
#include "Editor/Tools/Bake/ImpostorViews.h"
}

namespace
{
using Engine::Components::ImpostorLayout;
using Engine::Serialization::JsonValue;

constexpr int Supersample = 2;

struct AtlasView { int column = 0, row = 0; View view; };

View ViewAlong(const glm::vec3& direction)
{
    View view;
    view.forward = glm::normalize(glm::dvec3(direction));
    view.right = glm::normalize(glm::dvec3(Shader::ImpostorViewRight(direction, direction.y, { 0.f, 1.f, 0.f }, { 0.f, 0.f, 1.f })));
    view.up = glm::cross(view.forward, view.right);
    return view;
}

std::vector<AtlasView> LayoutViews(const ImpostorJob& job, int cells)
{
    std::vector<AtlasView> views;
    const auto shared = [&](int column, int row)
    {
        views.push_back({ column, row, ViewAlong(Shader::ImpostorViewDirection(unsigned(job.layout), float(job.views),
            { float(column), float(row) })) });
    };
    switch (job.layout)
    {
    case ImpostorLayout::Hemisphere:
    case ImpostorLayout::Sphere:
        for (int index = 0; index < job.views * job.views; ++index) shared(index % job.views, index / job.views);
        break;
    case ImpostorLayout::Ring:
        for (int index = 0; index < job.views; ++index) shared(index % cells, index / cells);
        break;
    case ImpostorLayout::Billboard:
        views.push_back({ 0, 0, ViewAlong({ 0.f, 0.f, 1.f }) });
        break;
    case ImpostorLayout::Cross:
        for (int plane = 0; plane < job.views; ++plane)
            views.push_back({ plane % 2, plane / 2, ViewAlong(plane == 0 ? glm::vec3(0.f, 0.f, 1.f)
                : plane == 1 ? glm::vec3(1.f, 0.f, 0.f) : glm::vec3(0.f, 1.f, 0.f)) });
        break;
    }
    return views;
}

// One view's cell of the atlas: the share each texel covers, the colour with
// the foliage shading in it, and the normal in the quad's tangent frame.
struct Cell { Image color, alpha, normal, sun; double covered = 0.; };

// The object's depth seen from one direction of light.
struct SunView { View view; Image depth; };

// The share of the light along `sun` that reaches a point of the object.
double LightReaching(const SunView& sun, const glm::dvec3& position)
{
    const double texel = 1. / sun.view.scale, depth = glm::dot(position, sun.view.forward) + 3. * texel;
    const int x = int(std::floor((glm::dot(position, sun.view.right) - sun.view.low.x) * sun.view.scale));
    const int y = int(std::floor(sun.view.height - (glm::dot(position, sun.view.up) - sun.view.low.y) * sun.view.scale));
    int lit = 0;
    for (int row = -1; row <= 1; ++row)
        for (int column = -1; column <= 1; ++column)
            lit += *sun.depth.At(std::clamp(x + column, 0, sun.view.width - 1), std::clamp(y + row, 0, sun.view.height - 1)) <= depth;
    return lit / 9.;
}

// Light reaching a point as a + dot(b, direction), the least squares fit over
// the upper half: xyz = b, w = a. The directions are even in height and spread
// round the axis, where (direction - (0, .5, 0)) has the variances 1/3, 1/12, 1/3.
glm::dvec4 FitSun(const std::vector<SunView>& suns, const glm::dvec3& position)
{
    double mean = 0.;
    glm::dvec3 slope(0.);
    for (const SunView& sun : suns)
    {
        const double light = LightReaching(sun, position) / double(suns.size());
        mean += light;
        slope += light * (sun.view.forward - glm::dvec3(0., .5, 0.)) * glm::dvec3(3., 12., 3.);
    }
    return { slope, mean - .5 * slope.y };
}

std::vector<SunView> SunViews(const ImpostorJob& job, const std::vector<Surface>& surfaces, const glm::dvec3& center, double radius)
{
    std::vector<SunView> suns(size_t(job.sunDirections));
    Parallel(job.sunDirections, [&](int index)
    {
        const double height = (index + .5) / job.sunDirections, angle = index * 2.399963229728653;
        const double level = std::sqrt(1. - height * height);
        SunView& sun = suns[size_t(index)];
        sun.view = Framed(LookAlong({ level * std::cos(angle), height, level * std::sin(angle) }, { 0., 1., 0. }),
            center, radius, job.viewSize * Supersample * 2);
        sun.depth = Rasterize(surfaces, sun.view).depth;
    });
    return suns;
}

Cell BakeView(const ImpostorJob& job, const std::vector<Surface>& surfaces, const Bounds& bounds, const View& view,
    const std::vector<SunView>& suns)
{
    const Render render = Rasterize(surfaces, view);
    const glm::dvec3 center = bounds.Center(), half = glm::max((bounds.high - bounds.low) * .5, glm::dvec3(1e-3));
    Image color(view.width, view.height, 3), normal(view.width, view.height, 3);
    Image sun(suns.empty() ? 0 : view.width, suns.empty() ? 0 : view.height, 4);
    for (int y = 0; y < view.height; ++y)
        for (int x = 0; x < view.width; ++x)
        {
            if (*render.alpha.At(x, y) == 0.f) continue;
            const float* source = render.normal.At(x, y);
            glm::dvec3 n(source[0], source[1], source[2]);
            double light = 1.;
            const glm::dvec3 position = view.WorldAt(x, y, *render.depth.At(x, y));
            if (!suns.empty())
            {
                // In the quad's tangent frame, as the normal; ObjectSurface.hlsli
                // ImpostorLight decodes it.
                const glm::dvec4 fit = FitSun(suns, position);
                const glm::dvec3 slope(fit);
                float* target = sun.At(x, y);
                target[0] = float(glm::dot(slope, view.right) / 3.5 + .5);
                target[1] = float(-glm::dot(slope, view.up) / 3.5 + .5);
                target[2] = float(glm::dot(slope, view.forward) / 3.5 + .5);
                target[3] = float((fit.w + .5) / 2.);
            }
            if (job.foliageShading)
            {
                // Darker deep inside the crown and low down, which near levels
                // get from the sun's shadow; normals rounded toward the crown.
                const glm::dvec3 relative = (position - center) / half;
                const double deep = glm::length(relative);
                const double height = std::clamp((position.y - bounds.low.y) / std::max(bounds.high.y - bounds.low.y, 1e-3), 0., 1.);
                if (suns.empty()) light = (job.occlusionFloor + (1. - job.occlusionFloor) * std::pow(std::clamp((deep - .25) / .7, 0., 1.), .8)) *
                    (.72 + .28 * height);
                n = n * .55 + relative / std::max(deep, 1e-6) * .45;
                n /= std::max(glm::length(n), 1e-12);
            }
            for (int channel = 0; channel < 3; ++channel)
            {
                color.At(x, y)[channel] = float(render.albedo.At(x, y)[channel] * light);
                normal.At(x, y)[channel] = float(n[channel]);
            }
        }
    Cell cell;
    cell.covered = render.alpha.Mean();
    cell.alpha = Downsample(render.alpha, Supersample);
    cell.color = Downsample(color, Supersample);
    cell.normal = Downsample(normal, Supersample);
    if (!suns.empty()) cell.sun = Downsample(sun, Supersample);
    for (int y = 0; y < job.viewSize; ++y)
        for (int x = 0; x < job.viewSize; ++x)
        {
            const float weight = std::max(*cell.alpha.At(x, y), 1e-6f);
            float* n = cell.normal.At(x, y);
            // T = right, B = cross(N, T) * w = -up (the texture's v runs down), N = forward.
            const glm::dvec3 world = glm::normalize(glm::dvec3(n[0], n[1], n[2]) + 1e-9);
            const glm::dvec3 tangent = glm::normalize(glm::dvec3(glm::dot(world, view.right), -glm::dot(world, view.up),
                std::max(glm::dot(world, view.forward), .05)));
            for (int channel = 0; channel < 3; ++channel)
            {
                cell.color.At(x, y)[channel] /= weight;
                n[channel] = float(tangent[channel]);
            }
            if (!suns.empty())
                for (int channel = 0; channel < 4; ++channel) cell.sun.At(x, y)[channel] /= weight;
        }
    return cell;
}

// The part of a view that holds anything (low and high corner, 0-1, v down),
// with a texel round it for the filtered edge.
std::array<glm::dvec2, 2> CoveredArea(const Cell& cell)
{
    glm::ivec2 low(cell.alpha.width, cell.alpha.height), high(-1);
    for (int y = 0; y < cell.alpha.height; ++y)
        for (int x = 0; x < cell.alpha.width; ++x)
            if (*cell.alpha.At(x, y) > 0.f) low = glm::min(low, { x, y }), high = glm::max(high, { x, y });
    if (high.x < 0) return { glm::dvec2(0.), glm::dvec2(1.) };
    const glm::dvec2 size(cell.alpha.width, cell.alpha.height);
    return { glm::dvec2(glm::max(low - 1, 0)) / size, glm::min(glm::dvec2(high + 2) / size, 1.) };
}

// Camera-facing layouts: three quads the vertex shader places; their positions
// span a cube round the object, for its bounds only. Cross: a fixed quad per
// view through the centre, trimmed to what the view shows (areas). What the shader reads: uv, the quad's corner (v
// down); uvChannels[2], centre and radius; uvChannels[3], views per side (0:
// drawn as placed), the quad's number and the layout.
MeshFile ImpostorMesh(const ImpostorJob& job, const std::vector<AtlasView>& views, const std::vector<std::array<glm::dvec2, 2>>& areas,
    const glm::dvec3& center, double radius, int cells)
{
    const bool cross = job.layout == ImpostorLayout::Cross;
    const int planes[3][2]{ { 0, 1 }, { 2, 1 }, { 0, 2 } };
    const glm::dvec2 corners[4]{ { 0., 0. }, { 1., 0. }, { 1., 1. }, { 0., 1. } };
    MeshFile mesh;
    for (int quad = 0; quad < (cross ? int(views.size()) : 3); ++quad)
    {
        const uint32_t base = uint32_t(mesh.vertices.size());
        for (glm::dvec2 corner : corners)
        {
            if (cross) corner = glm::mix(areas[size_t(quad)][0], areas[size_t(quad)][1], corner);
            glm::dvec3 position = center, normal(0., 0., 1.), tangent(1., 0., 0.);
            glm::dvec2 uv = corner;
            if (cross)
            {
                const AtlasView& view = views[size_t(quad)];
                position += (view.view.right * (corner.x * 2. - 1.) + view.view.up * (1. - corner.y * 2.)) * radius;
                normal = view.view.forward;
                tangent = view.view.right;
                uv = (glm::dvec2(view.column, view.row) + corner) / double(cells);
            }
            else
            {
                position[planes[quad][0]] += (corner.x * 2. - 1.) * radius;
                position[planes[quad][1]] += (1. - corner.y * 2.) * radius;
            }
            Engine::Components::Mesh::Vertex vertex{};
            for (int axis = 0; axis < 3; ++axis)
            {
                vertex.pos[axis] = float(position[axis]);
                vertex.normal[axis] = float(normal[axis]);
                vertex.tangent[axis] = float(tangent[axis]);
                vertex.uvChannels[2][axis] = float(center[axis]);
            }
            vertex.tangent[3] = -1.f;
            for (int axis = 0; axis < 2; ++axis)
                vertex.uv[axis] = vertex.uv1[axis] = vertex.uvChannels[0][axis] = vertex.uvChannels[1][axis] = float(uv[axis]);
            for (float& value : vertex.color) value = 1.f;
            vertex.uvChannels[2][3] = float(radius);
            vertex.uvChannels[3][0] = cross ? 0.f : job.layout == ImpostorLayout::Billboard ? 1.f : float(job.views);
            vertex.uvChannels[3][1] = float(quad);
            vertex.uvChannels[3][2] = float(int(job.layout));
            mesh.vertices.push_back(vertex);
        }
        for (const uint32_t corner : { 0u, 3u, 2u, 0u, 2u, 1u }) mesh.indices.push_back(base + corner);
    }
    return mesh;
}

// The cutoff at which the atlas covers what the full-resolution views did:
// each texel holds the covered share of its footprint.
double MatchCutoff(const std::vector<Cell>& cells, double covered)
{
    double low = .05, high = .95;
    for (int step = 0; step < 20; ++step)
    {
        const double cutoff = (low + high) * .5;
        size_t above = 0, total = 0;
        for (const Cell& cell : cells)
        {
            total += cell.alpha.data.size();
            above += size_t(std::count_if(cell.alpha.data.begin(), cell.alpha.data.end(), [&](float value) { return value >= cutoff; }));
        }
        (double(above) / double(total) > covered ? low : high) = cutoff;
    }
    return std::round((low + high) * .5 * 1000.) / 1000.;
}

JsonValue NewMaterial(const ImpostorJob& job, double roughness)
{
    const auto color = [](double r, double g, double b)
    {
        JsonValue value = JsonValue::MakeArray();
        value.Push(JsonValue(r)).Push(JsonValue(g)).Push(JsonValue(b));
        return value;
    };
    const double tint = std::round(double(job.tint) * 1e4) / 1e4;
    JsonValue material = JsonValue::MakeObject();
    material.Set("version", JsonValue(1)).Set("baseColor", color(tint, tint, tint)).Set("specularModel", JsonValue("MetallicRoughness"));
    material.Set("metallic", JsonValue(0)).Set("roughness", JsonValue(job.foliageShading ? .86 : roughness));
    if (job.foliageShading)
        material.Set("ambientColor", color(.1, .115, .065)).Set("foliageTranslucency", JsonValue(.7))
            .Set("foliageColorVariation", JsonValue(.7)).Set("foliageSpecular", JsonValue(.25));
    material.Set("castsShadows", JsonValue(true)).Set("alphaEdgeFade", JsonValue(1.));
    return material;
}

// A material's mean roughness: the impostor has no texture for it. Metallic is
// left out: what a metal mirrors of the sky, an impostor shows as its colour
// (the woodland rocks are 0.77 metallic and came out black).
double MeanRoughness(Context& context, const JsonValue& material)
{
    const double roughness = material.Has("roughness") ? material["roughness"].AsDouble() : .8;
    const auto texture = context.ReadTexture(material["metallicRoughnessTexture"].AsString());
    if (!texture || texture->rgba.data.empty()) return roughness;
    // ReadTexture decodes colours; this channel is stored linear.
    double sum = 0.;
    const auto& data = texture->rgba.data;
    for (size_t index = 1; index < data.size(); index += 4) sum += LinearToSrgb(data[index]);
    return std::round(roughness * sum / double(data.size() / 4) * 1000.) / 1000.;
}

// The impostor's Mesh and Material on a child, as placement systems expect.
std::string PrefabText(const ImpostorJob& job)
{
    pugi::xml_document document;
    auto declaration = document.append_child(pugi::node_declaration);
    declaration.append_attribute("version") = "1.0";
    declaration.append_attribute("encoding") = "utf-8";
    auto prefab = document.append_child("Prefab");
    prefab.append_attribute("xmlns:components") = "urn:engine-components";
    prefab.append_attribute("version") = "1";
    prefab.append_attribute("type") = "prefab";
    const auto transform = [](pugi::xml_node object)
    {
        auto node = object.append_child("transform");
        const char* const values[3][2]{ { "Transform.position", "0 0 0" }, { "Transform.rotation", "0 0 0" }, { "Transform.scale", "1 1 1" } };
        for (const auto& value : values)
        {
            auto vector = node.append_child(value[0]);
            vector.append_attribute("_arrayEncoding") = "spaceSeparatedNumbers";
            vector.text().set(value[1]);
        }
    };
    auto root = prefab.append_child("object");
    root.append_attribute("name") = (job.name + "_Impostor").c_str();
    root.append_attribute("enabled") = "true";
    root.append_child("components");
    auto item = root.append_child("children").append_child("item");
    item.append_attribute("name") = "Impostor";
    item.append_attribute("enabled") = "true";
    transform(item);
    auto components = item.append_child("components");
    auto mesh = components.append_child("components:Mesh");
    mesh.append_attribute("Mesh.file") = job.mesh.c_str();
    mesh.append_attribute("Mesh.useLightProbes") = "false";
    components.append_child("components:Material").append_attribute("Material.materialAsset") = job.material.c_str();
    item.append_child("children");
    transform(root);
    std::ostringstream text;
    document.save(text, "  ", pugi::format_default, pugi::encoding_utf8);
    return text.str();
}
}

ImpostorJob MakeImpostorJob(const Engine::Components::Impostor& impostor)
{
    ImpostorJob job;
    job.name = impostor.BaseName();
    job.layout = impostor.Layout();
    job.views = impostor.Views();
    job.viewSize = impostor.ViewSize();
    job.foliageShading = impostor.foliageShading;
    job.occlusionFloor = impostor.occlusionFloor;
    job.tint = impostor.tint;
    job.sunDirections = impostor.sunShading ? std::clamp(impostor.sunDirections, 8, 128) : 0;
    job.mesh = impostor.MeshAsset();
    job.material = impostor.MaterialAsset();
    job.textureFolder = impostor.outputFolder + "/Textures";
    job.prefab = impostor.PrefabAsset();
    return job;
}

ImpostorJob ReadImpostorPrefab(const std::string& prefab)
{
    Engine::Components::Impostor impostor;
    const auto file = Context::Find(prefab);
    if (!Engine::Components::Impostor::ReadPrefabImpostor(prefab, impostor))
        throw std::runtime_error(prefab + " has no Impostor component on its root object: add one in the prefab.");
    ImpostorJob job = MakeImpostorJob(impostor);
    for (const PrefabPart& part : PrefabDocument(file).Parts())
        if (part.onRoot || impostor.includeChildren) job.parts.push_back({ part.baseMesh, part.baseMaterial, {}, part.toRoot });
    if (job.parts.empty()) throw std::runtime_error(prefab + " has no object with a Mesh and a Material asset to bake.");
    return job;
}

void BakeImpostor(Context& context, const ImpostorJob& job, float start, float end)
{
    const auto report = [&](double done) { context.Report(start + (end - start) * float(done), job.name); };
    report(0.);
    std::vector<Surface> surfaces;
    JsonValue first;
    for (const ImpostorJob::Part& part : job.parts)
    {
        context.Check();
        const JsonValue material = part.materialAsset.empty() ? part.material : Context::ReadMaterial(part.materialAsset);
        if (surfaces.empty()) first = material;
        surfaces.push_back(Placed(context.MakeSurface(Context::ReadMesh(Context::Find(part.mesh)), material), part.toObject));
    }
    const Bounds bounds = BoundsOf(surfaces);
    const double radius = std::max(bounds.radius * 1.02, 1e-4);
    const int cells = int(Shader::ImpostorAtlasCells(unsigned(job.layout), float(job.views)));
    const auto views = LayoutViews(job, cells);
    const std::vector<SunView> suns = SunViews(job, surfaces, bounds.Center(), radius);
    std::vector<Cell> baked(views.size());
    std::atomic<int> done{ 0 };
    Parallel(int(views.size()), [&](int index)
    {
        context.Check();
        baked[size_t(index)] = BakeView(job, surfaces, bounds, Framed(views[size_t(index)].view, bounds.Center(), radius, job.viewSize * Supersample), suns);
        report(.85 * ++done / double(views.size()));
    });
    double covered = 0.;
    for (const Cell& cell : baked) covered += cell.covered / double(baked.size());
    const double cutoff = MatchCutoff(baked, covered);

    const int size = cells * job.viewSize;
    Image color(size, size, 3), alpha(size, size, 1), normal(size, size, 3);
    Image sun(suns.empty() ? 0 : size, suns.empty() ? 0 : size, 4);
    for (size_t index = 0; index < baked.size(); ++index)
        for (int y = 0; y < job.viewSize; ++y)
        {
            const auto copy = [&](const Image& from, Image& to)
            {
                std::copy_n(from.At(0, y), size_t(job.viewSize) * from.channels,
                    to.At(views[index].column * job.viewSize, views[index].row * job.viewSize + y));
            };
            copy(baked[index].color, color);
            copy(baked[index].alpha, alpha);
            copy(baked[index].normal, normal);
            if (!suns.empty()) copy(baked[index].sun, sun);
        }
    std::vector<std::array<glm::dvec2, 2>> areas;
    for (const Cell& cell : baked) areas.push_back(CoveredArea(cell));
    baked.clear();
    context.Check();
    color = PushPullFill(color, alpha);
    normal = EncodeNormals(PushPullFill(normal, alpha));
    const auto colorPng = context.TemporaryFolder() / "color.png", normalPng = context.TemporaryFolder() / "normal.png";
    WritePng(colorPng, color, &alpha, true);
    WritePng(normalPng, normal, nullptr, false);
    report(.9);
    // Alpha stays each texel's covered share at every mip (--alpha-fill): the
    // shader tests it with hashed alpha as the leaves do, so a crown's gaps stay
    // gaps. The coverage-preserving rescale made far crowns a solid core.
    const std::string colorAsset = job.textureFolder + "/" + job.name + "_Octa_Color.ktx2";
    const std::string normalAsset = job.textureFolder + "/" + job.name + "_Octa_Normal.ktx2";
    char text[256];
    std::snprintf(text, sizeof(text), "--usage color --alpha-fill %g", cutoff);
    context.CookTexture(colorPng, StateSupport::AssetFileToWrite(colorAsset), text);
    context.CookTexture(normalPng, StateSupport::AssetFileToWrite(normalAsset), "--usage normal");
    std::string sunAsset;
    if (!suns.empty())
    {
        sunAsset = job.textureFolder + "/" + job.name + "_Octa_Sun.ktx2";
        sun = PushPullFill(sun, alpha);
        Image base(size, size, 1);
        for (size_t pixel = 0; pixel < base.data.size(); ++pixel) base.data[pixel] = sun.data[pixel * 4 + 3];
        const auto sunPng = context.TemporaryFolder() / "sun.png";
        WritePng(sunPng, sun, &base, false);
        context.CookTexture(sunPng, StateSupport::AssetFileToWrite(sunAsset), "--usage linear");
    }

    JsonValue material = Context::Exists(job.material) ? Context::ReadMaterial(job.material) : NewMaterial(job, MeanRoughness(context, first));
    material.Set("baseColorTexture", JsonValue(colorAsset)).Set("normalTexture", JsonValue(normalAsset));
    material.Set("metallicRoughnessTexture", JsonValue(sunAsset));
    material.Set("useVertexColors", JsonValue(false)).Set("alphaMode", JsonValue("Mask")).Set("alphaCutoff", JsonValue(cutoff));
    material.Set("normalScale", JsonValue(1)).Set("doubleSided", JsonValue(true)).Set("impostorBillboard", JsonValue(true));
    context.WriteMesh(StateSupport::AssetFileToWrite(job.mesh), ImpostorMesh(job, views, areas, bounds.Center(), radius, cells));
    context.WriteJson(StateSupport::AssetFileToWrite(job.material), material);
    context.WriteText(StateSupport::AssetFileToWrite(job.prefab), PrefabText(job));
    std::snprintf(text, sizeof(text), "%s: %s, %zu views of %d px, radius %.2f m, cutoff %g (LOD0 covers %.1f %% of the views)",
        job.name.c_str(), Engine::Components::ImpostorLayoutKey(job.layout), views.size(), job.viewSize, radius, cutoff, covered * 100.);
    context.Log(suns.empty() ? std::string(text) : text + (", sun shading from " + std::to_string(suns.size()) + " directions"));
    report(1.);
}
}
