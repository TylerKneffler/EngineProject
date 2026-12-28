#include "Grass/GrassBlades.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Rendering/Instancing/GpuInstanceGenerator.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <type_traits>

namespace
{
// GrassBlades.hlsl fieldData layout.
constexpr size_t HeaderFloats = 64, CellTableFloats = 256, MaximumCells = 64;
// The blade template: rows of two vertices (uv.x 0 and 1, uv.y root to tip)
// closing to a single tip vertex. Far blades are a pixel or two wide.
constexpr int Segments = 4, FarSegments = 2;
// GrassCards.hlsl CardBlades.
constexpr int BladesPerClump = 8, BladesPerCard = 5;

std::shared_ptr<Engine::Components::Mesh> BladeTemplate(Engine::Graphics::IGraphicsProvider* provider, int Segments,
    GrassBlades::Style style)
{
    using Vertex = Engine::Components::Mesh::Vertex;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    int blade = 0;   // in a clump, from 1 (uv1.x)
    const auto vertex = [&](float u, float v) {
        Vertex out{};
        out.pos[0] = u - .5f; out.pos[1] = v; out.pos[2] = 0.f;
        out.normal[2] = 1.f;
        out.uv[0] = u; out.uv[1] = v;
        out.uv1[0] = out.uvChannels[1][0] = float(blade);
        out.tangent[0] = 1.f; out.tangent[3] = 1.f;
        vertices.push_back(out);
    };
    if (style == GrassBlades::Style::Cards)
    {
        vertex(0.f, 0.f); vertex(1.f, 0.f); vertex(0.f, 1.f); vertex(1.f, 1.f);
        indices = {0, 1, 3, 0, 3, 2};
    }
    else for (int count = style == GrassBlades::Style::Clumps ? BladesPerClump : 1, number = 0; number < count; ++number)
    {
        const auto base = uint32_t(vertices.size());
        blade = count > 1 ? number + 1 : 0;
        for (int row = 0; row < Segments; ++row)
        {
            const float v = float(row) / Segments;
            vertex(0.f, v); vertex(1.f, v);
        }
        vertex(.5f, 1.f);
        for (int row = 0; row + 1 < Segments; ++row)
        {
            const uint32_t a = base + row * 2, b = a + 1, c = a + 3, d = a + 2;
            indices.insert(indices.end(), {a, b, c, a, c, d});
        }
        const uint32_t last = base + (Segments - 1) * 2, tip = base + Segments * 2;
        indices.insert(indices.end(), {last, last + 1, tip});
    }
    auto mesh = std::make_shared<Engine::Components::Mesh>();
    mesh->SetIndexedGeometry(std::move(vertices), std::move(indices));
    mesh->CreateBuffer(provider->GetBufferFactory());
    return mesh;
}
}

namespace
{
std::atomic<bool> s_unavailable{false};

// Compute constants (GrassBlades.hlsl BladeConstants).
struct BladeConstants
{
    float viewProjection[16];
    float camera[4];      // xyz camera position, w reach
    int32_t grid[4];      // patch origin x, z (in patches), patches per side, mode (0 generate, 1 reset)
    uint32_t draw[4];     // object slot, index count, capacity, flags (1 occlusion, 2 zero height)
    float ring[4];        // patch size, comes in from, to, hands over from
};
static_assert(sizeof(BladeConstants) == 128);

// Measurement only: ENGINE_GPU_GRASS_DEBUG=2 leaves the blades out, 3 draws
// zero-height blades, 4 acts as a renderer without blades.
int BladeDebug()
{
    static const int mode = [] { const char* v = std::getenv("ENGINE_GPU_GRASS_DEBUG"); return v ? std::atoi(v) : 0; }();
    return mode;
}
}

// One group per patch of the camera-centred grid: blades come from a
// deterministic hash of position, the terrain's height and paint and the
// meadow's density. `data` (header, cell table, per-cell height and paint
// grids) is documented in Shaders/GrassBlades/GrassBlades.hlsl; the material's
// shader (Assets/Shaders/GrassBlades.hlsl) builds each blade from its record.
struct GrassBladeGenerator final : Engine::Rendering::GpuInstanceGenerator
{
    float patchSize = 2.f;   // metres
    float reach = 60.f;      // metres
    // Where a far ring comes in (end 0: from the camera) and where this one
    // begins to hand over to the next (0: the last).
    float innerStart = 0.f, innerEnd = 0.f, handOver = 0.f;
    uint32_t bladesPerRecord = 1;   // a clump or card stands for this many

    const char* Shader() const override { return "GrassBlades.hlsl"; }

    Dispatch Prepare(const View& view) const override
    {
        BladeConstants blade{};
        std::memcpy(blade.viewProjection, &view.viewProjection[0][0], sizeof(blade.viewProjection));
        const float patch = std::max(.5f, patchSize), range = std::max(1.f, reach);
        blade.camera[0] = view.cameraPosition.x; blade.camera[1] = view.cameraPosition.y;
        blade.camera[2] = view.cameraPosition.z; blade.camera[3] = range;
        const int side = int(std::ceil(2.f * range / patch)) + 1;
        blade.grid[0] = int(std::floor((view.cameraPosition.x - range) / patch));
        blade.grid[1] = int(std::floor((view.cameraPosition.z - range) / patch));
        blade.grid[2] = side;
        blade.draw[0] = view.objectSlot; blade.draw[1] = view.indexCount;
        blade.draw[2] = capacity; blade.draw[3] = (view.occlusion ? 1u : 0u) | (BladeDebug() == 3 ? 2u : 0u) | bladesPerRecord << 8;
        blade.ring[0] = patch; blade.ring[1] = innerStart;
        blade.ring[2] = innerEnd; blade.ring[3] = handOver;
        Dispatch dispatch;
        dispatch.groups = uint32_t(side * side);
        dispatch.constantSize = sizeof(blade);
        std::memcpy(dispatch.generate.data(), &blade, sizeof(blade));
        blade.grid[3] = 1;
        std::memcpy(dispatch.reset.data(), &blade, sizeof(blade));
        return dispatch;
    }
};

bool GrassBlades::Enabled()
{
    // On by default; ENGINE_GPU_GRASS=0 keeps the mesh grass.
    static const bool enabled = [] {
        const char* value = std::getenv("ENGINE_GPU_GRASS");
        return !(value && value[0] == '0');
    }();
    return enabled && !s_unavailable.load(std::memory_order_relaxed);
}

void GrassBlades::ReadStyles(const std::string& list, Style (&styles)[MaximumRings])
{
    size_t start = 0;
    Style style = Style::Blades;
    for (Style& ring : styles)
    {
        if (start < list.size())
        {
            const size_t end = std::min(list.find(';', start), list.size());
            const std::string name = list.substr(start, end - start);
            style = name == "clumps" ? Style::Clumps : name == "cards" ? Style::Cards : Style::Blades;
            start = end + 1;
        }
        ring = style;
    }
}

std::shared_ptr<GrassBlades> GrassBlades::For(Engine::Scene::Scene& scene)
{
    auto registry = std::static_pointer_cast<GrassBlades>(scene.extensionState["GrassBlades"]);
    if (!registry)
    {
        registry = std::make_shared<GrassBlades>();
        scene.extensionState["GrassBlades"] = registry;
    }
    return registry;
}

void GrassBlades::SetCell(const void* key, glm::vec3 origin, int samples, float spacing,
    std::vector<float> heights, int paintSamples, float paintSpacing, std::vector<float> paint,
    std::vector<float> heightScale)
{
    auto& cell = m_cells[key];
    cell.origin = origin; cell.samples = samples; cell.spacing = spacing;
    cell.paintSamples = paintSamples; cell.paintSpacing = paintSpacing;
    cell.heights = std::move(heights); cell.paint = std::move(paint);
    cell.heightScale = std::move(heightScale);
    m_dirty = true;
}

void GrassBlades::RemoveCell(const void* key)
{
    if (m_cells.erase(key)) m_dirty = true;
    if (m_settingsKey == key) m_settingsKey = nullptr;
}

void GrassBlades::SetSettings(const void* key, const Settings& settings)
{
    if (m_settingsKey && m_settingsKey != key) return; // the first meadow field's settings hold
    m_settingsKey = key;
    static_assert(std::is_trivially_copyable_v<Settings>);
    if (std::memcmp(&m_settings, &settings, sizeof(Settings)) == 0) return;
    m_settings = settings;
    m_dirty = true;
}

void GrassBlades::Update(Engine::Scene::Scene& scene, Engine::Graphics::IGraphicsProvider* provider)
{
    if (!provider) return;
    for (auto& ring : m_rings) if (!ring.field) ring.field = std::make_shared<GrassBladeGenerator>();
    auto& nearest = *m_rings[0].field;
    if (BladeDebug() == 4) nearest.unavailable = true;   // tests the mesh grass fallback
    // The renderer cannot draw blades here: every meadow field goes back to
    // its mesh grass (GrassField::Refresh), so no backend is left bare.
    if (nearest.unavailable && !s_unavailable.exchange(true))
        std::fprintf(stderr, "GPU grass blades unavailable on this renderer; using mesh grass\n");
    if (m_dirty)
    {
        // The field's buffer and sizes are read by the camera pass's batching:
        // a frame still recording beside this update finishes first.
        scene.FenceRenderReaders("GrassBlades::Update");
        m_dirty = false;
        const auto& s = m_settings;
        std::vector<float> data(HeaderFloats + CellTableFloats, 0.f);
        const size_t cellCount = std::min(m_cells.size(), MaximumCells);
        const int samples = m_cells.empty() ? 33 : m_cells.begin()->second.samples;
        const float spacing = m_cells.empty() ? 4.f : m_cells.begin()->second.spacing;
        const int paintSamples = m_cells.empty() ? samples : m_cells.begin()->second.paintSamples;
        const float paintSpacing = m_cells.empty() ? spacing : m_cells.begin()->second.paintSpacing;
        // Each ring four times the last one's reach on patches four times the
        // size, so it runs as many patches with as many blades in each. A short
        // remainder joins the ring before it.
        constexpr float RingScale = 4.f, HandOverShare = .8f;
        float patch = 2.f, reach = s.reach, lastReach = s.reach;
        // Room for the blades in view: grows with a denser meadow, in steps, so
        // that dragging a setting does not make new buffers every frame.
        const auto blades = [](float density, float full, float range) {
            range = std::max(range, full);
            return density * full * full * (1.f + 2.f * std::log(range / full)); };
        const Settings usual;
        const float more = blades(s.shortDensity + s.tallDensity, s.keepDistance, s.reach) /
            blades(usual.shortDensity + usual.tallDensity, usual.keepDistance, usual.reach);
        const uint32_t capacity = uint32_t(float(s.capacity) * std::clamp(std::ceil(more * 2.f) * .5f, 1.f, 4.f));
        int rings = 0;
        for (auto& ring : m_rings) ring.used = false;
        for (float innerStart = 0.f, innerEnd = 0.f; rings < MaximumRings; ++rings)
        {
            auto& ring = m_rings[rings];
            const bool last = rings + 1 == MaximumRings || reach >= s.farReach;
            ring.used = true;
            const Style style = s.styles[rings];
            ring.field->bladesPerRecord = style == Style::Clumps ? BladesPerClump : style == Style::Cards ? BladesPerCard : 1;
            ring.field->capacity = capacity / ring.field->bladesPerRecord;
            ring.field->patchSize = patch;
            ring.field->reach = lastReach = reach;
            ring.field->innerStart = innerStart; ring.field->innerEnd = innerEnd;
            ring.field->handOver = last ? 0.f : reach * HandOverShare;
            if (last) { ++rings; break; }
            innerStart = ring.field->handOver; innerEnd = reach;
            reach *= RingScale; patch *= RingScale;
            if (reach * 1.3f >= s.farReach) reach = s.farReach;
        }
        const float fadeStart = rings > 1 ? lastReach * .7f : s.reach - s.fadeBand;
        const float header[] = {float(cellCount), float(samples), spacing, 0.f,
            s.shortDensity, s.tallDensity, s.fieldSize, s.fieldCoverage, s.shortUnderTall, float(s.seed),
            s.keepDistance, fadeStart, s.clumpSize, 0.f,
            s.shortHeight[0], s.shortHeight[1], s.tallHeight[0], s.tallHeight[1],
            s.shortWidth, s.tallWidth, s.dryShare, s.paint[0], s.paint[1],
            s.tussockSize, s.pocketWidth, s.pocketThinning, s.pocketShade, s.pocketLowering};
        std::copy(std::begin(header), std::end(header), data.begin());
        data[28] = float(paintSamples);
        data[29] = paintSpacing;
        data[30] = s.heightNoiseSize;
        data[31] = std::clamp(s.heightNoise, 0.f, 1.f);
        data[32] = 1.f;
        // Tuning only: ENGINE_GPU_GRASS_POCKET=size,width,thinning,shade,lowering.
        if (const char* pocket = std::getenv("ENGINE_GPU_GRASS_POCKET"))
            std::sscanf(pocket, "%f,%f,%f,%f,%f", &data[23], &data[24], &data[25], &data[26], &data[27]);
        size_t index = 0;
        for (const auto& [key, cell] : m_cells)
        {
            if (index >= cellCount) break;
            if (cell.samples != samples || cell.heights.size() != size_t(samples * samples) ||
                cell.paintSamples != paintSamples || cell.paint.size() != size_t(paintSamples * paintSamples)) continue;
            const size_t entry = HeaderFloats + index * 4;
            data[entry] = cell.origin.x; data[entry + 1] = cell.origin.z;
            data[entry + 2] = cell.origin.y; data[entry + 3] = float(data.size());
            data.insert(data.end(), cell.heights.begin(), cell.heights.end());
            data.insert(data.end(), cell.paint.begin(), cell.paint.end());
            if (cell.heightScale.size() == cell.heights.size())
                data.insert(data.end(), cell.heightScale.begin(), cell.heightScale.end());
            else data.insert(data.end(), cell.heights.size(), 1.f);
            ++index;
        }
        data[0] = float(index);
        if (nearest.data) m_retired.push_back(nearest.data);
        while (m_retired.size() > 4) m_retired.pop_front();
        std::shared_ptr<Engine::Graphics::IGraphicsBuffer> buffer = provider->GetBufferFactory()->CreateBuffer(
            Engine::Graphics::IGraphicsBuffer::Usage::ShaderResource,
            Engine::Graphics::IGraphicsBuffer::AccessMode::Upload,
            data.size() * sizeof(float), data.data(), sizeof(float));
        for (auto& ring : m_rings) ring.field->data = buffer;
    }
    for (int ring = 0; ring < MaximumRings; ++ring) UpdateCarrier(scene, provider, ring);
}

void GrassBlades::UpdateCarrier(Engine::Scene::Scene& scene, Engine::Graphics::IGraphicsProvider* provider, int index)
{
    auto& ring = m_rings[index];
    auto* carrier = ring.carrierId ? scene.FindObjectById(ring.carrierId) : nullptr;
    if (carrier && ring.used && ring.style != m_settings.styles[index])
    {
        carrier->enabled = false;
        scene.RequestRemoveObject(carrier);
        carrier = nullptr;
    }
    if (!carrier && !ring.used) return;
    if (!carrier)
    {
        ring.style = m_settings.styles[index];
        carrier = scene.AddObject(index ? "GPU grass blades, far " + std::to_string(index) : std::string("GPU grass blades"));
        carrier->runtimeOnly = true;
        carrier->layer = m_settings.projectLayer;
        auto* mesh = carrier->AddComponent<Engine::Components::Mesh>();
        auto instances = std::make_shared<Engine::Components::Mesh::InstanceData>();
        Engine::Components::Mesh::InstanceTransform identity{};
        identity.rows[0] = {1, 0, 0, 0}; identity.rows[1] = {0, 1, 0, 0}; identity.rows[2] = {0, 0, 1, 0};
        instances->transforms.push_back(identity);
        instances->placementIds.push_back(1);
        auto source = BladeTemplate(provider, index ? FarSegments : Segments, ring.style);
        const uint32_t indexCount = source->GetIndexCount();
        // Bounds everywhere: blades are culled per patch on the GPU.
        mesh->SetInstancedGeometry(source, instances, {{0, indexCount, 0, 1}},
            glm::vec3(-1.e6f), glm::vec3(1.e6f));
        mesh->instanceGenerator = ring.field;
        mesh->foliageWindStrength = std::clamp(m_settings.windStrength, 0.f, 1.f);
        mesh->usesGrassShadowBudget = true;
        auto* material = carrier->AddComponent<Engine::Components::Material>();
        if (ring.style == Style::Cards)
            material->LoadFromFile(Engine::Components::Mesh::ResolveFilePath("Assets/Materials/Grass/grass_card.material"));
        else material->diffuseColor = {1, 1, 1};
        material->useVertexColors = true;
        material->shader = ring.style == Style::Cards ? "Assets/Shaders/GrassCards.hlsl" : "Assets/Shaders/GrassBlades.hlsl";
        material->roughnessFactor = 1;
        material->metallicFactor = 0;
        material->doubleSided = true;
        material->castsShadows = false;
        ring.carrierId = scene.GetObjectId(carrier);
    }
    carrier->enabled = ring.used && ring.field->data && !m_cells.empty() && BladeDebug() != 2 && BladeDebug() != 4;
}
