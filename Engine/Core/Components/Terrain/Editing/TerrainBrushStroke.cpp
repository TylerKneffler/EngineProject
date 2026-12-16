#include "Core/Components/Terrain/Editing/TerrainBrushStroke.h"

#include "Core/Components/Terrain/Editing/TerrainBrushShape.h"
#include "Core/Components/Terrain/Editing/TerrainFoliageBrush.h"
#include "Core/Components/Terrain/Editing/TerrainPlacementBrush.h"
#include "Core/Components/Terrain/Terrain.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Volume/TerrainVolumeBuild.h"

#include <algorithm>
#include <cmath>

namespace Engine::Components
{
namespace
{
// The dab's centre moved at random by the brush's scatter.
glm::dvec3 Scattered(const TerrainStrokeSettings& settings, const glm::dvec3& local, uint32_t& random)
{
    if (!settings.brush || settings.brush->scatter <= 0.f) return local;
    const auto next = [&random] {
        random ^= random << 13; random ^= random >> 17;
        random ^= random << 5;
        return (random & 0xffffffu) / double(0x1000000);
    };
    const double distance = settings.brush->scatter * settings.radius * std::sqrt(next());
    const double angle = 6.283185307179586 * next();
    return {local.x + std::cos(angle) * distance, local.y, local.z + std::sin(angle) * distance};
}

bool IsVolumeTool(TerrainStrokeTool tool) { return tool >= TerrainStrokeTool::Rock; }

float VolumeRadius(const TerrainStrokeSettings& settings) { return std::clamp(settings.radius, .25f, 60.f); }
}

float TerrainBrushStroke::Spacing(const TerrainStrokeSettings& settings)
{
    if (settings.tool == TerrainStrokeTool::Place)
        return std::max(.1f, (settings.brush ? settings.brush->spacing : .5f) * 2.f * settings.radius);
    if (IsVolumeTool(settings.tool)) return std::max(.33f * VolumeRadius(settings), .25f);
    return std::max(settings.radius * .25f, .01f);
}

void TerrainBrushStroke::PlacementsChanged(TerrainManager* manager, const glm::dvec3& local)
{
    if (!manager) return;
    const double spanX = double(manager->cellsX) * manager->cellWidth;
    const double spanZ = double(manager->cellsY) * manager->cellDepth;
    if (spanX <= 0.0 || spanZ <= 0.0) return;
    manager->MarkMacroCellsDirty({int(std::floor(local.x / spanX)), int(std::floor(local.z / spanZ))});
}

int TerrainBrushStroke::Dab(Engine::Scene::Scene& scene, TerrainManager* manager, Terrain* terrain,
    const TerrainStrokeSettings& settings, const glm::dvec3& local, float amount, uint32_t& random)
{
    if (!manager && !terrain) return 0;
    const bool first = !m_active;
    if (first)
    {
        m_active = true;
        m_start = m_last = local;
    }
    if (settings.tool == TerrainStrokeTool::Place)
    {
        if (!settings.brush || (!first && glm::distance(local, m_last) < Spacing(settings))) return 0;
        TerrainPlacementDab dab;
        dab.center = Scattered(settings, local, random);
        dab.radius = settings.radius;
        dab.strength = std::clamp(settings.strength, 0.f, 1.f);
        dab.erase = settings.invert;
        dab.layer = settings.objectLayer;
        dab.shape = settings.shape;
        dab.yaw = glm::radians(settings.yawDegrees);
        dab.hardness = settings.hardness;
        dab.falloff = settings.falloff;
        const int changed = ApplyPlacementBrush(scene, manager, manager ? nullptr : terrain,
            *settings.brush, dab, random);
        m_last = local;
        if (changed > 0) PlacementsChanged(manager, local);
        return changed;
    }
    if (IsVolumeTool(settings.tool))
    {
        const double across = glm::length(glm::dvec2(local.x - m_last.x, local.z - m_last.z));
        if (!manager || (!first && (settings.tool == TerrainStrokeTool::MeshStamp || across < Spacing(settings)))) return 0;
        if (first) m_last = local;
        const int changed = EditVolume(*manager, settings, local);
        m_last = local;
        return changed;
    }
    if (settings.tool >= TerrainStrokeTool::Erode && settings.tool <= TerrainStrokeTool::Terrace)
        return Operate(manager, terrain, settings, local, amount);
    return Sculpt(manager, terrain, settings, local, amount, random);
}

int TerrainBrushStroke::Sculpt(TerrainManager* manager, Terrain* terrain, const TerrainStrokeSettings& settings,
    const glm::dvec3& local, float amount, uint32_t& random)
{
    const bool paint = settings.tool == TerrainStrokeTool::Paint;
    if (paint && settings.brush && settings.brush->terrain.foliage.Any())
    {
        // A Foliage brush paints its own layers, on any surface.
        if (!manager) return 0;
        TerrainFoliageDab dab;
        dab.radius = settings.radius;
        dab.centre = glm::vec3(Scattered(settings, local, random));
        dab.strength = std::clamp(settings.strength * amount, 0.f, 1.f);
        dab.erase = settings.invert;
        dab.hardness = settings.hardness;
        return ApplyFoliageBrush(*manager, *settings.brush, dab) ? 1 : 0;
    }
    const bool stamp = settings.tool == TerrainStrokeTool::Stamp;
    if (stamp && !settings.shape) return 0;
    // Stamp: Raise with the stamp's shape and height map.
    auto brush = paint ? Terrain::Brush::Paint
        : settings.tool == TerrainStrokeTool::Smooth ? Terrain::Brush::Blend
        : settings.tool == TerrainStrokeTool::Flatten ? Terrain::Brush::Flatten
        : settings.tool == TerrainStrokeTool::Lower ? Terrain::Brush::Lower : Terrain::Brush::Raise;
    if (settings.invert && brush == Terrain::Brush::Raise) brush = Terrain::Brush::Lower;
    else if (settings.invert && brush == Terrain::Brush::Lower) brush = Terrain::Brush::Raise;

    Terrain::BrushOptions options;
    options.hardness = settings.hardness;
    options.falloff = settings.falloff;
    if (settings.brush && settings.brush->terrain.rules.Any()) options.rules = &settings.brush->terrain.rules;
    options.flattenHeight = static_cast<float>(m_start.y);
    options.erase = paint && settings.invert;
    options.lushness = paint && settings.lushness;
    options.shape = settings.shape;
    options.shapeYaw = glm::radians(settings.yawDegrees);
    options.backed = stamp && settings.stampBacked;
    // The stamp stands on the ground where the stroke began and grows into
    // its own shape, no further.
    options.stopAtStamp = stamp;
    options.stampBase = static_cast<float>(m_start.y);
    options.stampHeightScale = settings.stampHeightScale;
    const float strength = settings.strength * amount;
    const glm::dvec3 centre = Scattered(settings, local, random);
    const bool changed = manager
        ? manager->ApplyBrush(centre.x, centre.z, settings.radius, strength, brush, settings.layer,
            settings.realignObjects, options)
        : terrain->ApplyBrush(static_cast<float>(centre.x), static_cast<float>(centre.z), settings.radius,
            strength, brush, settings.layer, settings.realignObjects, options);
    return changed ? 1 : 0;
}

// A small region operation under the brush, through the same cross-cell
// window as the Select tool, so erosion flows over cell borders without seams.
int TerrainBrushStroke::Operate(TerrainManager* manager, Terrain* terrain, const TerrainStrokeSettings& settings,
    const glm::dvec3& local, float amount)
{
    using Kind = TerrainRegionOperation::Kind;
    TerrainRegionOperation operation = settings.operation;
    const float rate = std::clamp(settings.strength * amount, 0.f, 4.f);
    const float spacing = manager ? std::max(manager->cellWidth, manager->cellDepth)
        : std::max(terrain->cellWidth, terrain->cellDepth);
    operation.strength = 1.f;
    switch (settings.tool)
    {
    case TerrainStrokeTool::Erode:
        // About half a droplet per covered sample per frame at strength 1,
        // new droplets every frame.
        operation.kind = Kind::Hydraulic;
        operation.dropletDensity = .5f * rate / std::max(1e-4f, spacing * spacing);
        operation.seed = m_seed++;
        break;
    case TerrainStrokeTool::Weather:
        operation.kind = Kind::Thermal;
        operation.iterations = 1;
        operation.strength = std::min(1.f, rate);
        break;
    case TerrainStrokeTool::Noise:
        operation.kind = Kind::Noise;
        operation.noiseAmplitude = settings.operation.noiseAmplitude * .1f * rate * (settings.invert ? -1.f : 1.f);
        break;
    default:
        operation.kind = Kind::Terrace;
        operation.strength = std::min(1.f, .2f * rate);
        break;
    }
    const auto mask = TerrainRegionMask::Circle({local.x, local.z}, settings.radius, settings.hardness);
    const bool changed = manager ? manager->EditRegion(mask, operation, settings.realignObjects)
        : terrain->EditRegion(mask, operation, settings.realignObjects);
    return changed ? 1 : 0;
}

// Edits are capsules from the last dab, so a stroke is a few smooth edits
// rather than a string of spheres.
int TerrainBrushStroke::EditVolume(TerrainManager& manager, const TerrainStrokeSettings& settings,
    const glm::dvec3& local)
{
    using Edit = TerrainVolumeEdit;
    const float hardness = std::clamp(settings.hardness, 0.f, 1.f);
    if (settings.tool == TerrainStrokeTool::MeshStamp)
    {
        // One mesh at the point less the sink, turned with the brush's rotation.
        if (settings.stampMesh.empty()) return 0;
        Edit edit;
        edit.shape = Edit::Shape::Mesh;
        edit.meshPath = settings.stampMesh;
        edit.subtract = settings.stampCarve != settings.invert;
        edit.a = {float(local.x), float(local.y) - settings.stampSink, float(local.z)};
        edit.b = glm::vec3(std::max(settings.stampScale, .01f));
        edit.yaw = settings.yawDegrees;
        edit.blend = .02f + .3f * (1.f - hardness);
        edit.detail = settings.volumeDetail;
        edit.stitch = settings.stampMerge;
        edit.band = std::clamp(settings.stampBand, 0.f, 50.f);
        edit.materialPath = settings.stampMaterial;
        return edit.ResolveMesh() && manager.AddVolumeEdit(edit, true) ? 1 : 0;
    }
    const float radius = VolumeRadius(settings);
    const float blend = .5f + radius * .6f * (1.f - hardness);
    if (settings.tool == TerrainStrokeTool::Ledge)
    {
        // Levels to the height where the stroke began: cut above, fill below.
        const float level = static_cast<float>(m_start.y);
        Edit cut;
        cut.shape = Edit::Shape::Box;
        cut.subtract = true;
        cut.a = {float(local.x), level + radius, float(local.z)};
        cut.b = {radius, radius, radius};
        cut.radius = radius * .25f;
        cut.blend = blend;
        Edit fill = cut;
        fill.subtract = false;
        fill.a.y = level - radius * .5f;
        fill.b.y = radius * .5f;
        cut.detail = fill.detail = settings.volumeDetail;
        const bool changed = manager.AddVolumeEdit(cut, true);
        return manager.AddVolumeEdit(fill, true) || changed ? 1 : 0;
    }
    const bool detailOnly = settings.tool == TerrainStrokeTool::Detail;
    Edit edit;
    edit.shape = Edit::Shape::Capsule;
    edit.subtract = (settings.tool == TerrainStrokeTool::Carve) != settings.invert;
    edit.a = glm::vec3(m_last);
    edit.b = glm::vec3(local);
    edit.radius = radius;
    edit.blend = blend;
    edit.detail = detailOnly ? std::max(settings.volumeDetail, 2) : settings.volumeDetail;
    edit.detailOnly = detailOnly;
    return manager.AddVolumeEdit(edit, !detailOnly) ? 1 : 0;
}
}
