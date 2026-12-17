#include "pch.h"
#include "Editor/Tools/Bake/CardCrowns.h"

#include "Editor/Tools/Bake/BakeContext.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <limits>
#include <numeric>
#include <optional>
#include <random>
#include <set>

namespace Engine::Editor::Bake
{
namespace fs = std::filesystem;
using Engine::Serialization::JsonValue;

namespace
{
constexpr int Supersample = 2;

struct LeafTriangle { glm::dvec3 center{ 0. }; double area = 0.; size_t surface = 0, triangle = 0; };

struct Card
{
    std::vector<Surface> surfaces;
    View view;                      // forward is the card's normal
    double depth = 0.;              // along it
    double left = 0., right = 0., bottom = 0., top = 0.;
    int x = 0, y = 0, width = 0, height = 0;    // in the atlas, with a pixel of gutter round it
};

// The patch of each triangle: k-means by area, started spread out.
std::vector<int> GroupLeaves(const std::vector<LeafTriangle>& leaves, int count)
{
    std::mt19937 random(7);
    const auto pick = [&](const std::vector<double>& weights)
    {
        double at = double(random()) / 4294967296. * std::accumulate(weights.begin(), weights.end(), 0.);
        for (size_t index = 0; index < weights.size(); ++index)
            if ((at -= weights[index]) < 0.) return leaves[index].center;
        return leaves.back().center;
    };
    const auto squared = [](const glm::dvec3& a, const glm::dvec3& b) { return glm::dot(a - b, a - b); };
    std::vector<double> weights;
    for (const auto& leaf : leaves) weights.push_back(leaf.area);
    std::vector<glm::dvec3> centers{ pick(weights) };
    while (int(centers.size()) < count)
    {
        for (size_t index = 0; index < leaves.size(); ++index)
        {
            double nearest = std::numeric_limits<double>::max();
            for (const auto& center : centers) nearest = std::min(nearest, squared(leaves[index].center, center));
            weights[index] = nearest * leaves[index].area;
        }
        centers.push_back(pick(weights));
    }
    std::vector<int> labels(leaves.size(), 0);
    for (int step = 0; step < 30; ++step)
    {
        std::vector<glm::dvec4> sums(centers.size(), glm::dvec4(0.));
        for (size_t index = 0; index < leaves.size(); ++index)
        {
            for (size_t center = 0; center < centers.size(); ++center)
                if (squared(leaves[index].center, centers[center]) < squared(leaves[index].center, centers[size_t(labels[index])]))
                    labels[index] = int(center);
            sums[size_t(labels[index])] += glm::dvec4(leaves[index].center, 1.) * leaves[index].area;
        }
        for (size_t center = 0; center < centers.size(); ++center)
            if (sums[center].w > 0.) centers[center] = glm::dvec3(sums[center]) / sums[center].w;
    }
    return labels;
}

// The direction in which the points vary least (Jacobi rotations of their covariance).
glm::dvec3 FlattestAxis(const std::vector<glm::dvec3>& points, const glm::dvec3& center)
{
    glm::dmat3 a(0.), vectors(1.);
    for (const auto& point : points) a += glm::outerProduct(point - center, point - center) / double(points.size());
    for (int sweep = 0; sweep < 24; ++sweep)
        for (const auto& [p, q] : { std::pair(0, 1), std::pair(0, 2), std::pair(1, 2) })
        {
            if (std::abs(a[p][q]) < 1e-15) continue;
            const double angle = .5 * std::atan2(2. * a[p][q], a[q][q] - a[p][p]);
            glm::dmat3 turn(1.);
            turn[p][p] = turn[q][q] = std::cos(angle);
            turn[q][p] = std::sin(angle);
            turn[p][q] = -std::sin(angle);
            a = glm::transpose(turn) * a * turn;
            vectors = vectors * turn;
        }
    const int axis = a[0][0] <= a[1][1] && a[0][0] <= a[2][2] ? 0 : a[1][1] <= a[2][2] ? 1 : 2;
    return glm::normalize(vectors[axis]);
}

View CardView(const glm::dvec3& normal)
{
    return LookAlong(normal, std::abs(normal.y) > .9 ? glm::dvec3(0., 0., -1.) : glm::dvec3(0., 1., 0.));
}

Card MakeCard(std::vector<Surface> surfaces, const std::vector<glm::dvec3>& points, const View& view, double depth, double margin, double slack)
{
    Card card;
    card.surfaces = std::move(surfaces);
    card.view = view;
    card.depth = depth;
    card.left = card.bottom = std::numeric_limits<double>::max();
    card.right = card.top = -card.left;
    for (const auto& point : points)
    {
        const double u = glm::dot(point, view.right), v = glm::dot(point, view.up);
        card.left = std::min(card.left, u);
        card.right = std::max(card.right, u);
        card.bottom = std::min(card.bottom, v);
        card.top = std::max(card.top, v);
    }
    const double border = slack * std::max(card.right - card.left, card.top - card.bottom) + margin;
    card.left -= border; card.right += border; card.bottom -= border; card.top += border;
    return card;
}

// A simple shadow from straight above, baked into the cards' colour: leaves
// under others are darker, so the crown's top stays lit and its inside and
// underside darken as the mesh levels' own shadows make them. Without it the
// flat cards read as one tone against the shadow they cast.
class ShadeFromAbove
{
public:
    explicit ShadeFromAbove(const std::vector<Surface>& leaves)
    {
        const Bounds bounds = BoundsOf(leaves);
        m_view = LookAlong({ 0., 1., 0. }, { 0., 0., -1. });
        m_view.scale = 4.;      // pixels per metre
        m_view.low = { bounds.low.x - 1., -bounds.high.z - 1. };
        m_view.width = int(std::ceil((bounds.high.x - bounds.low.x + 2.) * m_view.scale));
        m_view.height = int(std::ceil((bounds.high.z - bounds.low.z + 2.) * m_view.scale));
        m_top = Rasterize(leaves, m_view).depth;
        for (float& height : m_top.data) if (!std::isfinite(height)) height = float(bounds.low.y);
        m_top = Blur(m_top, 2);
    }

    double At(const glm::dvec3& point) const
    {
        const int x = int((glm::dot(point, m_view.right) - m_view.low.x) * m_view.scale);
        const int y = m_view.height - 1 - int((glm::dot(point, m_view.up) - m_view.low.y) * m_view.scale);
        const double below = std::max(double(*m_top.At(std::clamp(x, 0, m_view.width - 1), std::clamp(y, 0, m_view.height - 1))) - point.y, 0.);
        constexpr double Darkest = .45, Falloff = 3.;   // metres of leaves for most of the darkening
        return Darkest + (1. - Darkest) * std::exp(-below / Falloff);
    }

private:
    View m_view;
    Image m_top;
};

// Places the cards in rows; the height they take.
int Pack(std::vector<Card>& cards, int width)
{
    std::vector<Card*> order;
    for (Card& card : cards) order.push_back(&card);
    std::stable_sort(order.begin(), order.end(), [](const Card* a, const Card* b) { return a->height > b->height; });
    int x = 0, y = 0, row = 0;
    for (Card* card : order)
    {
        if (x + card->width > width) { x = 0; y += row; row = 0; }
        card->x = x;
        card->y = y;
        x += card->width;
        row = std::max(row, card->height);
    }
    return y + row;
}

// The covered share from six views: four round, two from above.
double Coverage(const std::vector<Surface>& surfaces, const glm::dvec3& center, double radius)
{
    const double views[6][2]{ { 0., 5. }, { 90., 5. }, { 180., 5. }, { 270., 5. }, { 45., 40. }, { 225., 40. } };
    double shares[6]{};
    Parallel(6, [&](int index)
    {
        const double yaw = glm::radians(views[index][0]), pitch = glm::radians(views[index][1]);
        shares[index] = CoveredShare(surfaces, Framed(LookAlong({ std::cos(pitch) * std::sin(yaw), std::sin(pitch),
            std::cos(pitch) * std::cos(yaw) }, { 0., 1., 0. }), center, radius, 192));
    });
    return std::accumulate(std::begin(shares), std::end(shares), 0.) / 6.;
}

void WritePreview(const fs::path& file, const std::vector<Surface>& tree, const std::vector<Surface>& cards, const glm::dvec3& center, double radius)
{
    constexpr int Size = 256;
    const double views[5][2]{ { 0., 5. }, { 60., 5. }, { 135., 5. }, { 250., 5. }, { 30., 60. } };
    Image sheet(Size * 5, Size * 2, 3, .35f);
    Parallel(10, [&](int index)
    {
        const double yaw = glm::radians(views[index % 5][0]), pitch = glm::radians(views[index % 5][1]);
        const Render render = Rasterize(index < 5 ? tree : cards, Framed(LookAlong({ std::cos(pitch) * std::sin(yaw), std::sin(pitch),
            std::cos(pitch) * std::cos(yaw) }, { 0., 1., 0. }), center, radius, Size));
        for (int y = 0; y < Size; ++y)
            for (int x = 0; x < Size; ++x)
                if (*render.alpha.At(x, y) > 0.f) std::copy_n(render.albedo.At(x, y), 3, sheet.At(index % 5 * Size + x, index / 5 * Size + y));
    });
    WritePng(file, sheet, nullptr, true);
}

int LevelCount(const std::vector<PrefabPart>& parts)
{
    size_t levels = 0;
    for (const auto& part : parts) levels = std::max(levels, part.lodMeshes.size());
    return 1 + int(levels);
}

// The level whose mesh name has this in it, or 0.
int LevelNamed(const std::vector<PrefabPart>& parts, const std::string& text)
{
    for (const auto& part : parts)
        for (size_t index = 0; index < part.lodMeshes.size(); ++index)
            if (part.lodMeshes[index].find(text) != std::string::npos) return int(index) + 1;
    return 0;
}

void DropLevel(std::vector<PrefabPart>& parts, int level)
{
    for (auto& part : parts)
        for (auto* list : { &part.lodMeshes, &part.lodMaterials })
            if (size_t(level) <= list->size()) list->erase(list->begin() + level - 1);
}

// The file for an asset in the Assets folder that holds another: that one's
// file ends in its path below Assets.
fs::path Beside(const std::string& asset, const std::string& known, const fs::path& knownFile)
{
    const std::string file = knownFile.generic_string();
    const size_t below = known.size() - std::min<size_t>(known.size(), 7);
    if (known.rfind("Assets/", 0) != 0 || asset.rfind("Assets/", 0) != 0 || file.size() <= below) return asset;
    return fs::path(file.substr(0, file.size() - below)) / asset.substr(7);
}

enum class Outcome { Baked, NotNeeded };

Outcome BakeTree(Context& context, const std::string& prefab, const CardCrownSettings& settings)
{
    const std::string name = fs::path(prefab).stem().string(), suffix = settings.farLevel ? "_FarCards" : "_Cards";
    const fs::path prefabFile = Context::Find(prefab);
    PrefabDocument document(prefabFile);
    auto parts = document.Parts();
    const int atlasSize = settings.atlasSize > 0 ? settings.atlasSize : settings.farLevel ? 256 : 1024;
    bool dropped = false;
    // Impostors were a level once; this level's last bake goes as well.
    for (const std::string& old : { std::string("Impostor"), suffix + ".mesh" })
        for (int level; (level = LevelNamed(parts, old)) != 0; dropped = true) DropLevel(parts, level);
    const int nearLevel = LevelNamed(parts, "_Cards.mesh"), farLevel = LevelNamed(parts, "_FarCards.mesh");
    std::vector<size_t> leaves;
    for (size_t index = 0; index < parts.size(); ++index)
        if (Context::ReadMaterial(parts[index].baseMaterial)["alphaMode"].AsString() == "Mask") leaves.push_back(index);
    const auto isLeaves = [&](size_t index) { return std::find(leaves.begin(), leaves.end(), index) != leaves.end(); };
    // The far crown is the last level and takes the near cards' trunk, or the
    // last mesh's; the near cards come after the last mesh, before a far crown.
    const int cardLevel = settings.farLevel || !farLevel ? LevelCount(parts) : farLevel;
    const int lastMesh = settings.farLevel && nearLevel ? nearLevel : cardLevel - 1;
    const auto skip = [&](const std::string& why)
    {
        context.Log(name + ": " + why);
        if (dropped && !settings.dryRun) document.SaveLevels(context, parts);
        return Outcome::NotNeeded;
    };
    if (leaves.empty()) return skip("no alpha-masked leaves, so no cards.");
    if (settings.farLevel && !nearLevel && !settings.farWithoutNear)
        return skip("no near cards: its last mesh is the far level (--far-without-near bakes one).");
    if (!settings.farLevel)
    {
        uint64_t vertices = 0;
        std::error_code ignored;
        for (const auto& part : parts)
            if (Context::Exists(part.MeshAt(lastMesh)))
                vertices += fs::file_size(Context::Find(part.MeshAt(lastMesh)), ignored) / sizeof(Engine::Components::Mesh::Vertex);
        if (vertices < uint64_t(std::max(settings.minimumVertices, 0)))
            return skip("its last mesh level has about " + std::to_string(vertices) + " vertices and stays the far level.");
    }

    const auto surfaceAt = [&](const PrefabPart& part, int level) -> std::optional<Surface>
    {
        const std::string mesh = part.MeshAt(level);
        if (mesh.empty()) return std::nullopt;
        return Placed(context.MakeSurface(Context::ReadMesh(Context::Find(mesh)), Context::ReadMaterial(part.MaterialAt(level))), part.toRoot);
    };
    std::vector<Surface> leafSurfaces, trunkSurfaces, lastTrunk;
    for (size_t index = 0; index < parts.size(); ++index)
    {
        (isLeaves(index) ? leafSurfaces : trunkSurfaces).push_back(*surfaceAt(parts[index], 0));
        if (!settings.farLevel && !isLeaves(index))
            if (auto surface = surfaceAt(parts[index], lastMesh)) lastTrunk.push_back(std::move(*surface));
    }

    std::vector<LeafTriangle> triangles;
    glm::dvec3 low(std::numeric_limits<double>::max()), high = -low;
    for (size_t surface = 0; surface < leafSurfaces.size(); ++surface)
        for (size_t index = 0; index < leafSurfaces[surface].triangles.size(); ++index)
        {
            const glm::uvec3& corners = leafSurfaces[surface].triangles[index];
            const auto& positions = leafSurfaces[surface].vertices->positions;
            const glm::dvec3 &a = positions[corners.x], &b = positions[corners.y], &c = positions[corners.z];
            triangles.push_back({ (a + b + c) / 3., std::max(.5 * glm::length(glm::cross(b - a, c - a)), 1e-8), surface, index });
            low = glm::min(low, triangles.back().center);
            high = glm::max(high, triangles.back().center);
        }
    if (triangles.empty()) return skip("its leaf meshes are empty, so no cards.");
    const glm::dvec3 crown = (low + high) * .5;
    const double diameter = std::max({ high.x - low.x, high.y - low.y, high.z - low.z });
    // Near, a patch per 16 m2 or so of the crown's outline. At that distance the
    // forest is bound by its vertices, so each card is what the GPU pays for.
    const int patches = std::min(settings.farLevel ? std::max(2, settings.farPatches)
        : std::clamp(int(std::lround(.06 * diameter * diameter)), 10, 24), int(triangles.size()));
    const auto labels = GroupLeaves(triangles, patches);
    context.Check();

    std::vector<Card> cards;
    for (int patch = 0; patch < patches; ++patch)
    {
        std::vector<Surface> own;
        std::vector<glm::dvec3> points;
        for (size_t surface = 0; surface < leafSurfaces.size(); ++surface)
        {
            Surface part = leafSurfaces[surface];
            part.triangles.clear();
            std::set<uint32_t> corners;
            for (size_t index = 0; index < triangles.size(); ++index)
                if (labels[index] == patch && triangles[index].surface == surface)
                {
                    part.triangles.push_back(leafSurfaces[surface].triangles[triangles[index].triangle]);
                    for (int corner = 0; corner < 3; ++corner) corners.insert(part.triangles.back()[corner]);
                }
            for (const uint32_t corner : corners) points.push_back(part.vertices->positions[corner]);
            if (!part.triangles.empty()) own.push_back(std::move(part));
        }
        if (points.empty()) continue;
        glm::dvec3 center(0.);
        for (const auto& point : points) center += point / double(points.size());
        glm::dvec3 normal = FlattestAxis(points, center);
        if (glm::dot(normal, center - crown) < 0.) normal = -normal;
        // The patch's own plane and a crossed one through its outward normal, so
        // that a patch seen edge-on still covers what its leaves do.
        const glm::dvec3 crossed = glm::normalize(glm::cross(normal, std::abs(normal.y) < .9 ? glm::dvec3(0., 1., 0.) : glm::dvec3(1., 0., 0.)));
        for (const glm::dvec3& facing : { normal, crossed })
            cards.push_back(MakeCard(own, points, CardView(facing), glm::dot(center, facing), .05, .02));
    }
    // The far crown carries the trunk on two crossed vertical cards: every far
    // tree drawing its LOD2 trunk cost 3 to 10 ms of bark.
    if (settings.farLevel && !trunkSurfaces.empty())
    {
        std::vector<glm::dvec3> bark;
        for (const auto& surface : trunkSurfaces) bark.insert(bark.end(), surface.vertices->positions.begin(), surface.vertices->positions.end());
        std::sort(bark.begin(), bark.end(), [](const glm::dvec3& a, const glm::dvec3& b) { return a.y < b.y; });
        const size_t foot = std::max<size_t>(bark.size() / 10, 1);
        glm::dvec3 axis(0.);
        for (size_t index = 0; index < foot; ++index) axis += bark[index] / double(foot);
        for (const glm::dvec3& facing : { glm::dvec3(1., 0., 0.), glm::dvec3(0., 0., 1.) })
            cards.push_back(MakeCard(trunkSurfaces, bark, CardView(facing), glm::dot(axis, facing), .05, 0.));
    }

    // As sharp as fits: the cards fill about 70 % of the atlas.
    double area = 0.;
    for (const Card& card : cards) area += (card.right - card.left) * (card.top - card.bottom);
    double density = std::sqrt(.7 * atlasSize * atlasSize / std::max(area, 1e-6));
    for (bool fits = false; !fits; density *= fits ? 1. : .95)
    {
        fits = true;
        for (Card& card : cards)
        {
            card.width = std::max(4, int(std::ceil((card.right - card.left) * density)) + 2);
            card.height = std::max(4, int(std::ceil((card.top - card.bottom) * density)) + 2);
            fits = fits && card.width <= atlasSize;
        }
        fits = fits && Pack(cards, atlasSize) <= atlasSize;
    }

    Image color(atlasSize, atlasSize, 3), alpha(atlasSize, atlasSize, 1), normals(atlasSize, atlasSize, 3);
    for (size_t pixel = 2; pixel < normals.data.size(); pixel += 3) normals.data[pixel] = 1.f;
    MeshFile mesh;
    const ShadeFromAbove shade(leafSurfaces);
    Parallel(int(cards.size()), [&](int index)
    {
        context.Check();
        const Card& card = cards[size_t(index)];
        View view = card.view;
        view.low = { card.left, card.bottom };
        view.width = (card.width - 2) * Supersample;
        view.height = (card.height - 2) * Supersample;
        view.scale = view.width / (card.right - card.left);
        Render render = Rasterize(card.surfaces, view);
        for (int y = 0; y < view.height; ++y)
            for (int x = 0; x < view.width; ++x)
                if (*render.alpha.At(x, y) > 0.f)
                {
                    const float light = float(shade.At(view.WorldAt(x, y, *render.depth.At(x, y))));
                    for (int channel = 0; channel < 3; ++channel) render.albedo.At(x, y)[channel] *= light;
                }
        const Image smallColor = Downsample(render.albedo, Supersample), smallAlpha = Downsample(render.alpha, Supersample),
            smallNormal = Downsample(render.normal, Supersample);
        for (int y = 0; y < smallAlpha.height; ++y)
            for (int x = 0; x < smallAlpha.width; ++x)
            {
                const float covered = *smallAlpha.At(x, y), *n = smallNormal.At(x, y);
                *alpha.At(card.x + 1 + x, card.y + 1 + y) = covered;
                // The leaves' normals rounded toward the card's, in its tangent
                // frame: T = right, B = -up (v runs down), N.
                const glm::dvec3 world = glm::normalize(glm::normalize(glm::dvec3(n[0], n[1], n[2]) + 1e-9) * .6 + view.forward * .4);
                const glm::dvec3 tangent = glm::normalize(glm::dvec3(glm::dot(world, view.right), -glm::dot(world, view.up),
                    std::max(glm::dot(world, view.forward), .05)));
                for (int channel = 0; channel < 3; ++channel)
                {
                    color.At(card.x + 1 + x, card.y + 1 + y)[channel] = smallColor.At(x, y)[channel] / std::max(covered, 1e-6f);
                    normals.At(card.x + 1 + x, card.y + 1 + y)[channel] = float(tangent[channel]);
                }
            }
    });
    for (const Card& card : cards)
    {
        const double metre = (card.right - card.left) / (card.width - 2);
        const double right = card.left + (card.width - 2) * metre, top = card.bottom + (card.height - 2) * metre;
        const uint32_t base = uint32_t(mesh.vertices.size());
        for (const auto& [u, v] : { std::pair(card.left, card.bottom), std::pair(right, card.bottom), std::pair(right, top), std::pair(card.left, top) })
        {
            Engine::Components::Mesh::Vertex vertex{};
            const glm::dvec3 position = card.view.right * u + card.view.up * v + card.view.forward * card.depth;
            for (int axis = 0; axis < 3; ++axis)
            {
                vertex.pos[axis] = float(position[axis]);
                vertex.normal[axis] = float(card.view.forward[axis]);
                vertex.tangent[axis] = float(card.view.right[axis]);
            }
            vertex.tangent[3] = -1.f;
            vertex.uv[0] = vertex.uv1[0] = float(card.x + 1 + (u == card.left ? 0 : card.width - 2)) / float(atlasSize);
            vertex.uv[1] = vertex.uv1[1] = float(card.y + 1 + (v == card.bottom ? card.height - 2 : 0)) / float(atlasSize);
            for (float& value : vertex.color) value = 1.f;
            mesh.vertices.push_back(vertex);
        }
        for (const uint32_t corner : { 0u, 1u, 2u, 0u, 2u, 3u }) mesh.indices.push_back(base + corner);
    }
    color = PushPullFill(color, alpha);

    // The cutoff at which the cards cover what LOD0 does.
    std::vector<Surface> tree = leafSurfaces;
    tree.insert(tree.end(), trunkSurfaces.begin(), trunkSurfaces.end());
    const Bounds bounds = BoundsOf(tree);
    const double radius = bounds.radius * 1.02, target = Coverage(tree, bounds.Center(), radius);
    auto atlas = std::make_shared<Texture>();
    atlas->rgba = Image(atlasSize, atlasSize, 4);
    for (size_t pixel = 0; pixel < alpha.data.size(); ++pixel)
    {
        std::copy_n(color.data.data() + pixel * 3, 3, atlas->rgba.data.data() + pixel * 4);
        atlas->rgba.data[pixel * 4 + 3] = alpha.data[pixel];
    }
    std::vector<Surface> drawn = lastTrunk;
    drawn.push_back(context.MakeSurface(mesh, JsonValue::MakeObject()));
    drawn.back().texture = atlas;
    double from = .05, to = .95, covered = 0.;
    for (int step = 0; step < 8; ++step)
    {
        context.Check();
        drawn.back().alphaCutoff = (from + to) * .5;
        covered = Coverage(drawn, bounds.Center(), radius);
        (covered > target ? from : to) = drawn.back().alphaCutoff;
    }
    const double cutoff = std::round(drawn.back().alphaCutoff * 1000.) / 1000.;
    char text[256];
    std::snprintf(text, sizeof(text), "%s%s: %zu cards from %d patches (crown %.1f m), %.0f px/m, cutoff %g; covers %.1f %% of the view, LOD0 %.1f %%",
        name.c_str(), suffix.c_str(), cards.size(), patches, diameter, density, cutoff, covered * 100., target * 100.);
    context.Log(text);
    if (!settings.previewFolder.empty())
        WritePreview(fs::path(settings.previewFolder) / (name + suffix + ".png"), tree, drawn, bounds.Center(), radius);
    if (settings.dryRun) return Outcome::Baked;

    // Beside the leaves' own: <folder>/Meshes, Materials and Textures.
    const std::string folder = fs::path(parts[leaves.front()].baseMesh).parent_path().parent_path().generic_string() + "/";
    const std::string meshAsset = folder + "Meshes/" + name + suffix + ".mesh", materialAsset = folder + "Materials/" + name + suffix + ".material";
    const std::string colorAsset = folder + "Textures/" + name + suffix + "_Color.ktx2", normalAsset = folder + "Textures/" + name + suffix + "_Normal.ktx2";
    const auto file = [&](const std::string& asset) { return Beside(asset, prefab, prefabFile); };
    const fs::path colorPng = context.TemporaryFolder() / "color.png", normalPng = context.TemporaryFolder() / "normal.png";
    WritePng(colorPng, color, &alpha, true);
    WritePng(normalPng, EncodeNormals(PushPullFill(normals, alpha)), nullptr, false);
    std::snprintf(text, sizeof(text), "--usage color --alpha-cutoff %g", cutoff);
    context.CookTexture(colorPng, file(colorAsset), text);
    context.CookTexture(normalPng, file(normalAsset), "--usage normal");
    context.WriteMesh(file(meshAsset), mesh);
    // The leaves' own material with the cards' textures.
    JsonValue material = Context::ReadMaterial(parts[leaves.front()].baseMaterial);
    material.Set("baseColorTexture", JsonValue(colorAsset)).Set("normalTexture", JsonValue(normalAsset));
    material.Set("metallicRoughnessTexture", JsonValue("")).Set("occlusionTexture", JsonValue(""));
    material.Set("useVertexColors", JsonValue(false)).Set("alphaMode", JsonValue("Mask")).Set("alphaCutoff", JsonValue(cutoff));
    material.Set("normalScale", JsonValue(1)).Set("doubleSided", JsonValue(true));
    material.Erase("impostorBillboard");
    context.WriteJson(file(materialAsset), material);

    // The cards go on the first leaf part, the other leaves are hidden, and the
    // near cards keep the last mesh's trunk.
    for (size_t index = 0; index < parts.size(); ++index)
    {
        PrefabPart& part = parts[index];
        part.lodMeshes.resize(std::max(part.lodMeshes.size(), size_t(cardLevel - 1)));
        part.lodMaterials.resize(std::max(part.lodMaterials.size(), part.lodMeshes.size()));
        std::string levelMesh, levelMaterial;
        if (index == leaves.front()) { levelMesh = meshAsset; levelMaterial = materialAsset; }
        else if (!settings.farLevel && !isLeaves(index))
        {
            levelMesh = part.MeshAt(lastMesh);
            levelMaterial = lastMesh >= 1 ? part.lodMaterials[size_t(lastMesh) - 1] : "";
        }
        part.lodMeshes.insert(part.lodMeshes.begin() + cardLevel - 1, levelMesh);
        part.lodMaterials.insert(part.lodMaterials.begin() + cardLevel - 1, levelMaterial);
    }
    document.SaveLevels(context, parts);
    return Outcome::Baked;
}
}

std::string BakeCardCrowns(Context& context, const std::vector<std::string>& prefabs, const CardCrownSettings& settings)
{
    size_t baked = 0;
    for (size_t index = 0; index < prefabs.size(); ++index)
    {
        context.Check();
        context.Report(float(index) / float(prefabs.size()), prefabs[index]);
        if (BakeTree(context, prefabs[index], settings) == Outcome::Baked) ++baked;
    }
    return std::to_string(baked) + (settings.dryRun ? " card crowns tried" : " card crowns baked") + ", " +
        std::to_string(prefabs.size() - baked) + " trees do not need one.";
}
}
