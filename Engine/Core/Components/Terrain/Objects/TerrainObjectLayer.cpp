#include "Core/Components/Terrain/Objects/TerrainObjectLayer.h"
#include "Core/Scene/Object.h"
#include "Core/Inspection/IInspectorUi.h"
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/quaternion.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_set>
#include "Core/Serialization/HexBytes.h"
#include "Core/Serialization/PrefabLoadProfile.h"
#include "Core/Serialization/PrefabLod.h"
#include <glm/gtc/matrix_transform.hpp>
#include "Core/Components/Terrain/TerrainManager.h"

namespace Engine::Components
{
TerrainObjectLayer::TerrainObjectLayer()
{
    SetTypeName(COMPONENT_TYPE_NAME(TerrainObjectLayer));
    RegisterField("viewDistance", viewDistance, "Object LOD");
    RegisterField("lod1Distance", lod1Distance, "Object LOD");
    RegisterField("lod2Distance", lod2Distance, "Object LOD");
    RegisterField("lodHysteresis", lodHysteresis, "Object LOD");
    RegisterField("lodReferenceHeight", lodReferenceHeight, "Object LOD");
    RegisterField("screenLodSelection", screenLodSelection, "Object LOD");
    RegisterField("distanceLodOverride", distanceLodOverride, "Object LOD");
    RegisterField("conformToGround", conformToGround, "Placement");
    RegisterField("snapToGround", snapToGround, "Placement");
    RegisterField("farObjects", farObjects, "Placement");
    RegisterField("screenLod1Pixels", screenLod1Pixels, "Object LOD");
    RegisterField("screenLod2Pixels", screenLod2Pixels, "Object LOD");
    RegisterField("screenLodHysteresis", screenLodHysteresis, "Object LOD");
    RegisterField("shadowDistance", shadowDistance, "Object LOD");
    RegisterField("farShadowDistance", farShadowDistance, "Object LOD");
    RegisterField("shadowFadeWidth", shadowFadeWidth, "Object LOD");
    RegisterField("shadowLod", shadowLod, "Object LOD");
}

float TerrainObjectLayer::GetShadowFadeWidth() const
{
    return std::clamp(std::isfinite(shadowFadeWidth) ? shadowFadeWidth : 1.f,
        0.f, std::max(0.f, shadowDistance));
}

ObjectLodProfileData TerrainObjectLayer::GetObjectLodProfile(
    const std::string& asset) const
{
    ObjectLodProfileData profile;
    if (Owner)
        for (const auto* component : Owner->Components)
            if (const auto* provider = dynamic_cast<const ObjectLodProvider*>(component))
                if (const auto profiles = provider->GetObjectLodProfiles();
                    profiles.count(asset))
                {
                    profile = profiles.at(asset);
                    break;
                }

    if (const auto found = objectLods.find(asset); found != objectLods.end())
    {
        const auto& authored = found->second;
        if (!authored.meshes.empty()) profile.meshes = authored.meshes;
        if (!authored.shadowMeshes.empty()) profile.shadowMeshes = authored.shadowMeshes;
        if (!authored.distances.empty()) profile.distances = authored.distances;
        // Layer-level LOD selection remains the compatibility fallback. A
        // provider can opt in to screen-size selection and tune its thresholds.
        if (authored.screenSizeSelection || authored.distanceOverride ||
            !authored.screenThresholdsPixels.empty())
        {
            profile.screenSizeSelection = authored.screenSizeSelection;
            profile.distanceOverride = authored.distanceOverride;
            if (!authored.screenThresholdsPixels.empty())
                profile.screenThresholdsPixels = authored.screenThresholdsPixels;
            profile.hysteresis = authored.hysteresis;
        }
        if (authored.shadowDistance > 0.f)
            profile.shadowDistance = authored.shadowDistance;
        if (authored.cullAfterLastLod)
        {
            profile.cullAfterLastLod = true;
            profile.finalLodCullDistance = authored.finalLodCullDistance;
        }
    }
    // Without an authored chain, a prefab supplies its own levels
    // (Mesh.lodMeshes / Material.lodMaterials, see PrefabLod.h).
    if (profile.meshes.empty() && Engine::Serialization::PrefabLod::IsPrefab(asset))
        if (auto chain = Engine::Serialization::PrefabLod::Chain(asset); chain.size() > 1)
            profile.meshes = std::move(chain);
    return profile;
}

std::map<std::string, std::vector<std::string>> TerrainObjectLayer::GetDefinedObjectLods(
    const std::vector<std::string>* placementAssets) const
{
    std::map<std::string, std::vector<std::string>> definitions;
    if (Owner)
        for (const auto* component : Owner->Components)
            if (const auto* provider = dynamic_cast<const ObjectLodProvider*>(component))
                for (const auto& [asset, profile] : provider->GetObjectLodProfiles())
                    definitions[asset] = profile.meshes;
    // Placement-only prefabs use the levels the prefab itself defines.
    const auto ownChain = [](const std::string& asset) {
        return Engine::Serialization::PrefabLod::IsPrefab(asset)
            ? Engine::Serialization::PrefabLod::Chain(asset)
            : std::vector<std::string>{asset};
    };
    if (placementAssets)
    {
        for (const auto& asset : *placementAssets)
            if (!definitions.count(asset)) definitions[asset] = ownChain(asset);
    }
    else
    {
        for (const auto& placement : placements)
            if (!definitions.count(placement.asset)) definitions[placement.asset] = ownChain(placement.asset);
    }
    for (const auto& [asset, settings] : objectLods)
        if (!settings.meshes.empty() || !settings.shadowMeshes.empty())
            definitions[asset] = settings.meshes.empty()
                ? ownChain(asset) : settings.meshes;
    for (auto& [asset, meshes] : definitions)
    {
        meshes.erase(std::remove(meshes.begin(), meshes.end(), std::string{}), meshes.end());
        if (meshes.empty()) meshes.push_back(asset);
        if (meshes.size() > MaximumObjectLods) meshes.resize(MaximumObjectLods);
    }
    return definitions;
}

size_t TerrainObjectLayer::GetMaximumDefinedObjectLodCount() const
{
    // Match provider precedence and layer overrides in GetDefinedObjectLods.
    // Placement-only prefabs contribute their own levels. Use the distinct
    // asset list kept by prefab preparation rather than scanning a dense
    // layer's placements; before it exists, distinct spellings are collected.
    std::map<std::string, std::vector<std::string>> definitions;
    {
        std::vector<std::string> collected;
        const std::vector<std::string>* assets = &m_prefabPlacementAssets;
        if (!m_prefabPlacementAssetsValid)
        {
            const std::string* previous = nullptr;
            for (const auto& placement : placements)
            {
                if (previous && *previous == placement.asset) continue;
                previous = &placement.asset;
                if (std::find(collected.begin(), collected.end(), placement.asset) == collected.end())
                    collected.push_back(placement.asset);
            }
            assets = &collected;
        }
        for (const auto& asset : *assets)
            if (Engine::Serialization::PrefabLod::IsPrefab(asset))
                definitions[asset] = Engine::Serialization::PrefabLod::Chain(asset);
    }
    if (Owner)
        for (const auto* component : Owner->Components)
            if (const auto* provider = dynamic_cast<const ObjectLodProvider*>(component))
                for (const auto& [asset, profile] : provider->GetObjectLodProfiles())
                    definitions[asset] = profile.meshes;
    for (const auto& [asset, settings] : objectLods)
        if (!settings.meshes.empty() || !settings.shadowMeshes.empty())
            definitions[asset] = settings.meshes.empty() &&
                Engine::Serialization::PrefabLod::IsPrefab(asset)
                ? Engine::Serialization::PrefabLod::Chain(asset) : settings.meshes;

    size_t maximum = 1;
    for (const auto& [asset, meshes] : definitions)
    {
        (void)asset;
        const size_t count = static_cast<size_t>(std::count_if(meshes.begin(),
            meshes.end(), [](const std::string& mesh) { return !mesh.empty(); }));
        maximum = std::max(maximum, std::min(count, MaximumObjectLods));
    }
    return maximum;
}

std::vector<std::string> TerrainObjectLayer::GetObjectShadowLodMeshes(
    const std::string& asset, const std::vector<std::string>& visibleMeshes) const
{
    std::vector<std::string> meshes = GetObjectLodProfile(asset).shadowMeshes;
    meshes.erase(std::remove(meshes.begin(), meshes.end(), std::string{}),
        meshes.end());
    if (meshes.size() > MaximumObjectLods) meshes.resize(MaximumObjectLods);
    if (meshes.empty()) return visibleMeshes;
    return meshes;
}

std::vector<float> TerrainObjectLayer::GetObjectLodDistances(const std::string& asset, size_t lodCount) const
{
    const size_t count = std::min(lodCount, MaximumObjectLods);
    std::vector<float> result;
    const auto authoredDistances = GetObjectLodProfile(asset).distances;
    const float maximum = std::isfinite(viewDistance) ? std::clamp(viewDistance, 1.f, 100000.f) : 18.f;
    for (size_t i = 1; i < count; ++i)
    {
        float distance = count == 3 ? (i == 1 ? lod1Distance : lod2Distance) : maximum * float(i) / float(count);
        if (i <= authoredDistances.size())
            distance = authoredDistances[i - 1];
        if (!std::isfinite(distance)) distance = maximum * float(i) / float(count);
        result.push_back(std::clamp(distance, result.empty() ? 0.f : result.back(), maximum));
    }
    return result;
}

std::vector<float> TerrainObjectLayer::GetDrawLodDistances(const std::string& asset, size_t lodCount,
    float assetHeight) const
{
    if (!layerLodDistances || lodCount < 2 || lodCount > 3) return GetObjectLodDistances(asset, lodCount);
    const float maximum = std::isfinite(viewDistance) ? std::clamp(viewDistance, 1.f, 100000.f) : 18.f;
    // Shorter than the reference: switches proportionally closer (see
    // lodReferenceHeight), never further.
    const float scale = lodReferenceHeight > 0.f && assetHeight > 0.f
        ? std::clamp(assetHeight / lodReferenceHeight, .2f, 1.f) : 1.f;
    // Three levels: lod1Distance and lod2Distance; two (a mesh and its
    // far level): the far level takes over at lod2Distance, as in a chain of three.
    if (lodCount == 2) return {std::clamp(lod2Distance * scale, 0.f, maximum)};
    const float first = std::clamp(lod1Distance * scale, 0.f, maximum);
    return {first, std::clamp(lod2Distance * scale, first, maximum)};
}

glm::quat TerrainObjectLayer::SurfaceRotation(const glm::vec3& normal,
    float yawDegrees)
{
    const glm::vec3 up = glm::length(normal) > 1.e-5f
        ? glm::normalize(normal) : glm::vec3(0.f, 1.f, 0.f);
    return glm::normalize(glm::rotation(glm::vec3(0.f, 1.f, 0.f), up) *
        glm::angleAxis(glm::radians(yawDegrees), glm::vec3(0.f, 1.f, 0.f)));
}

glm::mat4 TerrainObjectLayer::PlacementTransform(
    const Placement& placement) const
{
    const glm::quat rotation = conformToGround
        ? glm::angleAxis(glm::radians(placement.yawDegrees),
            glm::vec3(0.f, 1.f, 0.f))
        : SurfaceRotation(placement.normal, placement.yawDegrees);
    glm::mat4 transform = glm::translate(glm::mat4(1.f), placement.position) *
        glm::toMat4(rotation) *
        glm::scale(glm::mat4(1.f), placement.AxisScale());
    if (conformToGround && placement.normal.y > .05f)
    {
        // A shear changes each vertex's base height to follow the sampled
        // ground plane. The local Y axis remains vertical, so the plant itself
        // does not lean with the terrain.
        const float gradientX = -placement.normal.x / placement.normal.y;
        const float gradientZ = -placement.normal.z / placement.normal.y;
        transform[0][1] = gradientX * transform[0][0] +
            gradientZ * transform[0][2];
        transform[2][1] = gradientX * transform[2][0] +
            gradientZ * transform[2][2];
    }
    return transform;
}

namespace
{
void PlacementHash(uint64_t& hash,const void* data,size_t size)
{ const auto* bytes=static_cast<const uint8_t*>(data); for(size_t i=0;i<size;++i) { hash^=bytes[i]; hash*=1099511628211ull; } }
template<class T> void AppendBytes(std::vector<uint8_t>& out,const T& value)
{ const auto* bytes=reinterpret_cast<const uint8_t*>(&value); out.insert(out.end(),bytes,bytes+sizeof(value)); }
std::string EncodePackedPlacements(
    const std::vector<TerrainObjectLayer::Placement>& placements)
{
    // The table lists the assets in index order (first appearance), which is
    // how the reader numbers them. Before 2026-11-25 it was written in name
    // order, so any layer with assets first met out of name order read back
    // with its species swapped (baked forests drew rocks for bushes).
    std::map<std::string, uint32_t> assetIds;
    std::vector<const std::string*> assetOrder;
    for (const auto& placement : placements)
        if (assetIds.emplace(placement.asset, static_cast<uint32_t>(assetIds.size())).second)
            assetOrder.push_back(&placement.asset);
    // "TLP1": 8 floats per placement. "TLP2" adds the per-axis stretch (3
    // more), written only when a placement has one, so layers without it
    // save exactly as before.
    const bool stretched = std::any_of(placements.begin(), placements.end(),
        [](const auto& placement) { return placement.IsStretched(); });
    std::vector<uint8_t> bytes;
    AppendBytes(bytes, uint32_t(stretched ? 0x32504c54 : 0x31504c54));
    AppendBytes(bytes, static_cast<uint32_t>(placements.size()));
    AppendBytes(bytes, static_cast<uint32_t>(assetOrder.size()));
    for (const std::string* asset : assetOrder)
    {
        AppendBytes(bytes, static_cast<uint32_t>(asset->size()));
        bytes.insert(bytes.end(), asset->begin(), asset->end());
    }
    for (const auto& placement : placements)
    {
        AppendBytes(bytes, placement.id);
        AppendBytes(bytes, assetIds.at(placement.asset));
        for (float value : {placement.position.x, placement.position.y,
            placement.position.z, placement.normal.x, placement.normal.y,
            placement.normal.z, placement.yawDegrees, placement.scale})
            AppendBytes(bytes, value);
        if (stretched)
            for (int axis = 0; axis < 3; ++axis) AppendBytes(bytes, placement.stretch[axis]);
    }
    return Engine::Serialization::EncodeHex(bytes);
}
bool DecodePackedPlacements(const std::string& text,
    std::vector<TerrainObjectLayer::Placement>& placements)
{
    std::vector<uint8_t> bytes;
    if (!Engine::Serialization::DecodeHex(text, bytes)) return false;
    size_t cursor = 0;
    auto read = [&](auto& value) {
        if (cursor + sizeof(value) > bytes.size()) return false;
        std::memcpy(&value, bytes.data() + cursor, sizeof(value));
        cursor += sizeof(value);
        return true;
    };
    uint32_t magic = 0, count = 0, assetCount = 0;
    if (!read(magic) || (magic != 0x31504c54 && magic != 0x32504c54) || !read(count) ||
        count > 1000000 || !read(assetCount) || assetCount > 4096) return false;
    const bool stretched = magic == 0x32504c54;
    std::vector<std::string> assets;
    assets.reserve(assetCount);
    for (uint32_t i = 0; i < assetCount; ++i)
    {
        uint32_t length = 0;
        if (!read(length) || length == 0 || length > 4096 ||
            cursor + length > bytes.size()) return false;
        assets.emplace_back(reinterpret_cast<const char*>(bytes.data() + cursor),
            length);
        cursor += length;
    }
    std::vector<TerrainObjectLayer::Placement> decoded;
    decoded.reserve(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        TerrainObjectLayer::Placement placement;
        uint32_t assetIndex = 0;
        float values[8]{};
        if (!read(placement.id) || !read(assetIndex) || assetIndex >= assets.size())
            return false;
        for (float& value : values) if (!read(value) || !std::isfinite(value))
            return false;
        placement.asset = assets[assetIndex];
        placement.position = {values[0], values[1], values[2]};
        placement.normal = {values[3], values[4], values[5]};
        placement.yawDegrees = values[6];
        placement.scale = std::max(0.f, values[7]);
        if (stretched)
            for (int axis = 0; axis < 3; ++axis)
            {
                if (!read(placement.stretch[axis]) || !std::isfinite(placement.stretch[axis]))
                    return false;
                placement.stretch[axis] = std::max(0.f, placement.stretch[axis]);
            }
        decoded.push_back(std::move(placement));
    }
    if (cursor != bytes.size()) return false;
    placements = std::move(decoded);
    return true;
}
}
void TerrainObjectLayer::SetHiddenAreas(std::shared_ptr<const std::vector<std::vector<glm::vec2>>> areas)
{
    if (areas && areas->empty()) areas.reset();
    if (!areas && !m_hiddenAreas) return;
    if (areas && m_hiddenAreas && *areas == *m_hiddenAreas) return;
    m_hiddenAreas = std::move(areas);
    ++m_hiddenRevision;
    MarkConfigurationDirty();
}

bool TerrainObjectLayer::IsPlacementHidden(const Placement& placement) const
{
    if (!m_hiddenAreas) return false;
    const glm::vec2 p(placement.position.x, placement.position.z);
    for (const auto& area : *m_hiddenAreas)
    {
        // Even-odd test against the footprint's edges.
        bool inside = false;
        for (size_t i = 0, j = area.size() - 1; i < area.size(); j = i++)
            if ((area[i].y > p.y) != (area[j].y > p.y) &&
                p.x < (area[j].x - area[i].x) * (p.y - area[i].y) / (area[j].y - area[i].y) + area[i].x)
                inside = !inside;
        if (inside) return true;
    }
    return false;
}

uint64_t TerrainObjectLayer::GetPlacementSignature() const
{
    uint64_t signature=1469598103934665603ull; std::unordered_set<uint64_t> used;
    PlacementHash(signature, &conformToGround, sizeof(conformToGround));
    // Hidden areas change what is drawn (only when there are any: baked data stays valid).
    if (m_hiddenAreas) PlacementHash(signature, &m_hiddenRevision, sizeof(m_hiddenRevision));
    for(uint32_t index=0;index<placements.size();++index)
    {
        const auto& p=placements[index];
        if(!p.id || used.count(p.id))
        {
            uint64_t id=1469598103934665603ull; PlacementHash(id,p.asset.data(),p.asset.size());
            PlacementHash(id,&p.position,sizeof(p.position)); PlacementHash(id,&index,sizeof(index));
            if(!id) id=1;
            while(used.count(id)) ++id;
            p.id=id;
        }
        used.insert(p.id);
        PlacementHash(signature,p.asset.data(),p.asset.size());
        PlacementHash(signature,&p.position,sizeof(p.position)); PlacementHash(signature,&p.normal,sizeof(p.normal));
        PlacementHash(signature,&p.yawDegrees,sizeof(float)); PlacementHash(signature,&p.scale,sizeof(float)); PlacementHash(signature,&p.id,sizeof(p.id));
        // Unstretched placements hash as before, so baked data stays valid.
        if(p.IsStretched()) PlacementHash(signature,&p.stretch,sizeof(p.stretch));
    }
    return signature;
}
void TerrainObjectLayer::AddPrepared(int x,int z,const PreparedPlacement& record) const
{
    auto& tile=m_prepared[{x,z}]; const auto& placement=placements[record.index];
    tile.groups[placement.asset].push_back(record);
    const glm::vec3 position(record.transform.rows[0].w,record.transform.rows[1].w,record.transform.rows[2].w);
    if(!tile.initialized) { tile.minimum=tile.maximum=position; tile.initialized=true; }
    else { tile.minimum=glm::min(tile.minimum,position); tile.maximum=glm::max(tile.maximum,position); }
    const glm::vec3 axisScale=glm::abs(placement.AxisScale());
    tile.maximumScale=std::max(tile.maximumScale,std::max({axisScale.x,axisScale.y,axisScale.z}));
}
const TerrainObjectLayer::PreparedTiles& TerrainObjectLayer::GetPreparedTiles(float requestedSpan) const
{
    const float span=std::max(1.f,requestedSpan);
    if(m_preparedRevision==GetConfigurationRevision() && m_preparedData==placements.data() && m_preparedCount==placements.size() && m_preparedSpan==span) return m_prepared;
    m_prepared.clear(); m_preparedSignature=GetPlacementSignature(); m_preparedSpan=span; m_loadedPrepared=false;
    for(uint32_t index=0;index<placements.size();++index)
    {
        const auto& p=placements[index]; const int x=int(std::floor(p.position.x/span)),z=int(std::floor(p.position.z/span));
        glm::mat4 matrix = PlacementTransform(p);
        matrix[3].x -= x * span;
        matrix[3].z -= z * span;
        PreparedPlacement record; record.index=index;
        for(int row=0;row<3;++row) record.transform.rows[row]={matrix[0][row],matrix[1][row],matrix[2][row],matrix[3][row]};
        AddPrepared(x,z,record);
    }
    m_preparedRevision=GetConfigurationRevision(); m_preparedData=placements.data(); m_preparedCount=placements.size(); return m_prepared;
}
std::string TerrainObjectLayer::SerializePrepared() const
{
    GetPreparedTiles(m_preparedSpan);
    std::vector<uint8_t> bytes; bytes.reserve(20+placements.size()*60);
    AppendBytes(bytes,uint32_t(0x31494c54)); AppendBytes(bytes,m_preparedSpan); AppendBytes(bytes,uint32_t(placements.size())); AppendBytes(bytes,m_preparedSignature);
    for(const auto& [tile,prepared]:m_prepared) for(const auto& [asset,records]:prepared.groups) for(const auto& record:records)
    { AppendBytes(bytes,record.index); AppendBytes(bytes,int32_t(tile.first)); AppendBytes(bytes,int32_t(tile.second)); AppendBytes(bytes,record.transform); }
    return Engine::Serialization::EncodeHex(bytes);
}
void TerrainObjectLayer::LoadPrepared(const std::string& text, uint64_t placementSignature)
{
    Engine::Serialization::PrefabLoadProfile::Stage stage("placement_restore_baked");
    if(text.size()!=2*(20+placements.size()*60)) return;
    std::vector<uint8_t> bytes; if(!Engine::Serialization::DecodeHex(text,bytes)) return;
    size_t cursor=0;
    const auto read=[&](auto& value) { std::memcpy(&value,bytes.data()+cursor,sizeof(value)); cursor+=sizeof(value); };
    uint32_t magic=0,count=0; float span=0; uint64_t signature=0;
    read(magic); read(span); read(count); read(signature);
    if(magic!=0x31494c54 || !std::isfinite(span) || span<1 || count!=placements.size() || signature!=placementSignature) return;
    PreparedTiles old=std::move(m_prepared); std::unordered_set<uint32_t> indices;
    for(uint32_t i=0;i<count;++i)
    {
        PreparedPlacement record; int32_t x=0,z=0; read(record.index); read(x); read(z); read(record.transform);
        bool valid=record.index<placements.size() && indices.insert(record.index).second;
        for(const auto& row:record.transform.rows) for(int c=0;c<4;++c) valid=valid && std::isfinite(row[c]);
        if(!valid) { m_prepared=std::move(old); return; }
        AddPrepared(x,z,record);
    }
    m_preparedSpan=span; m_preparedSignature=signature; m_preparedRevision=GetConfigurationRevision();
    m_preparedData=placements.data(); m_preparedCount=placements.size(); m_loadedPrepared=true;
}

TerrainObjectLayer::JsonValue TerrainObjectLayer::Serialize() const
{
    using Engine::Serialization::PrefabLoadProfile;
    PrefabLoadProfile::Stage caller(PrefabLoadProfile::Enabled()
        ? "placement_caller_" + PrefabLoadProfile::ActiveStage() + "_" + layerName +
            "_count_" + std::to_string(placements.size()) : "");
    PrefabLoadProfile::Stage total("placement_snapshot_total");
    auto baked = [&] {
        PrefabLoadProfile::Stage stage("placement_snapshot_prepared");
        return SerializePrepared();
    }();
    JsonValue out = Component::Serialize();
    out.Set("bakedInstances",JsonValue(std::move(baked)));
    out.Set("layerName", JsonValue(layerName));
    out.Set("conformToGround", JsonValue(conformToGround));
    out.Set("farObjects", JsonValue(farObjects));
    if (keepLodDetail) out.Set("keepLodDetail", JsonValue(true));
    if (farImpostors)
        out.Set("farImpostors", JsonValue(true)).Set("farImpostorDistance", JsonValue(farImpostorDistance));
    out.Set("snapToGround", JsonValue(snapToGround));
    if (allowStretch) out.Set("allowStretch", JsonValue(true));
    if (!drawNear) out.Set("drawNear", JsonValue(false));
    if (minimumDistance > 0.f) out.Set("minimumDistance", JsonValue(minimumDistance));
    if (colliderCellSize > 0.f)
    {
        out.Set("colliderCellSize", JsonValue(colliderCellSize));
        out.Set("colliderCellRadius", JsonValue(colliderCellRadius));
        if (!compoundColliders) out.Set("compoundColliders", JsonValue(false));
    }
    JsonValue lodEntries = JsonValue::MakeArray(objectLods.size());
    for (const auto& [asset, settings] : objectLods)
    {
        const size_t count = settings.meshes.empty()
            ? settings.distances.size() + 1 : settings.meshes.size();
        JsonValue meshes = JsonValue::MakeArray(settings.meshes.size());
        JsonValue shadowMeshes = JsonValue::MakeArray(settings.shadowMeshes.size());
        JsonValue distances = JsonValue::MakeArray(count > 0 ? count - 1 : 0);
        for (const auto& mesh : settings.meshes) meshes.Push(JsonValue(mesh));
        for (const auto& shadowMesh : settings.shadowMeshes)
            shadowMeshes.Push(JsonValue(shadowMesh));
        for (float distance : GetObjectLodDistances(asset, count)) distances.Push(JsonValue(distance));
        JsonValue entry = JsonValue::MakeObject().Set("asset", JsonValue(asset))
            .Set("meshes", std::move(meshes))
            .Set("shadowMeshes", std::move(shadowMeshes))
            .Set("distances", std::move(distances));
        // Saved only when set, so other layers save as before.
        if (settings.cullAfterLastLod && settings.finalLodCullDistance > 0.f)
            entry.Set("cullDistance", JsonValue(settings.finalLodCullDistance));
        lodEntries.Push(std::move(entry));
    }
    out.Set("objectLods", std::move(lodEntries));
    {
        PrefabLoadProfile::Stage stage("placement_snapshot_records");
        if (placements.size() > 32)
            out.Set("placementsPacked", JsonValue(EncodePackedPlacements(placements)));
        else
        {
            JsonValue entries = JsonValue::MakeArray(placements.size());
            for (const Placement& placement : placements)
            {
                JsonValue entry = JsonValue::MakeObject(6);
                JsonValue position = JsonValue::MakeArray(3);
                position.Push(JsonValue(placement.position.x))
                    .Push(JsonValue(placement.position.y)).Push(JsonValue(placement.position.z));
                JsonValue normal = JsonValue::MakeArray(3);
                normal.Push(JsonValue(placement.normal.x))
                    .Push(JsonValue(placement.normal.y)).Push(JsonValue(placement.normal.z));
                entry
                    .Set("id", JsonValue(std::to_string(placement.id)))
                    .Set("asset", JsonValue(placement.asset))
                    .Set("position", std::move(position))
                    .Set("normal", std::move(normal))
                    .Set("yawDegrees", JsonValue(placement.yawDegrees))
                    .Set("scale", JsonValue(placement.scale));
                if (placement.IsStretched())
                {
                    JsonValue stretch = JsonValue::MakeArray(3);
                    stretch.Push(JsonValue(placement.stretch.x))
                        .Push(JsonValue(placement.stretch.y)).Push(JsonValue(placement.stretch.z));
                    entry.Set("stretch", std::move(stretch));
                }
                entries.Push(std::move(entry));
            }
            out.Set("placements", std::move(entries));
        }
    }
    return out;
}

void TerrainObjectLayer::Deserialize(const JsonValue& value)
{
    Component::Deserialize(value);
    viewDistance = std::clamp(viewDistance, 1.f, 100000.f);
    lod1Distance = std::clamp(lod1Distance, 0.f, viewDistance);
    lod2Distance = std::clamp(lod2Distance, lod1Distance, viewDistance);
    lodHysteresis = std::clamp(lodHysteresis, 0.f, 10.f);
    lodReferenceHeight = std::clamp(lodReferenceHeight, 0.f, 500.f);
    shadowDistance = std::clamp(shadowDistance, 0.f, viewDistance);
    farShadowDistance = std::clamp(farShadowDistance, 0.f, viewDistance);
    shadowFadeWidth = GetShadowFadeWidth();
    shadowLod = std::clamp(shadowLod, -1, 2);
    layerName = value.Has("layerName") ? value["layerName"].AsString() : "Objects";
    conformToGround = value.Has("conformToGround") &&
        value["conformToGround"].AsBool();
    farObjects = !value.Has("farObjects") || value["farObjects"].AsBool();
    farImpostors = value.Has("farImpostors") && value["farImpostors"].AsBool();
    keepLodDetail = value.Has("keepLodDetail") && value["keepLodDetail"].AsBool();
    farImpostorDistance = value.Has("farImpostorDistance")
        ? std::clamp(value["farImpostorDistance"].AsFloat(), 0.f, 100000.f) : 4000.f;
    allowStretch = value.Has("allowStretch") && value["allowStretch"].AsBool();
    drawNear = !value.Has("drawNear") || value["drawNear"].AsBool();
    minimumDistance = value.Has("minimumDistance") ? std::clamp(value["minimumDistance"].AsFloat(), 0.f, 100000.f) : 0.f;
    if (!drawNear) suppressPrefabRendering = true;
    colliderCellSize = value.Has("colliderCellSize")
        ? std::clamp(value["colliderCellSize"].AsFloat(), 0.f, 100000.f) : 0.f;
    if (!std::isfinite(colliderCellSize)) colliderCellSize = 0.f;
    colliderCellRadius = value.Has("colliderCellRadius")
        ? std::clamp(value["colliderCellRadius"].AsInt(), 0, 64) : 1;
    compoundColliders = !value.Has("compoundColliders") || value["compoundColliders"].AsBool();
    {
        const std::string name = value.Has("layerName") ? value["layerName"].AsString() : layerName;
        snapToGround = value.Has("snapToGround") ? value["snapToGround"].AsBool()
            : (name == "Meadow grass" || name == "Procedural meadow grass" ||
                name == "Procedural far grass");
    }
    objectLods.clear();
    const auto& lodEntries = value["objectLods"];
    for (size_t i = 0; i < lodEntries.ArraySize(); ++i)
    {
        const auto& entry = lodEntries.ArrayAt(i);
        const std::string asset = entry["asset"].AsString();
        if (asset.empty()) continue;
        ObjectLods settings;
        const auto& meshes = entry["meshes"];
        for (size_t j = 0; j < std::min(meshes.ArraySize(), MaximumObjectLods); ++j)
            if (meshes.ArrayAt(j).IsString() && !meshes.ArrayAt(j).AsString().empty())
                settings.meshes.push_back(meshes.ArrayAt(j).AsString());
        const auto& shadowMeshes = entry["shadowMeshes"];
        for (size_t j = 0; j < std::min(shadowMeshes.ArraySize(), MaximumObjectLods); ++j)
            if (shadowMeshes.ArrayAt(j).IsString() && !shadowMeshes.ArrayAt(j).AsString().empty())
                settings.shadowMeshes.push_back(shadowMeshes.ArrayAt(j).AsString());
        const auto& distances = entry["distances"];
        const size_t count = settings.meshes.empty() ? MaximumObjectLods : settings.meshes.size();
        for (size_t j = 0; j < distances.ArraySize() && j + 1 < count; ++j)
            settings.distances.push_back(distances.ArrayAt(j).AsFloat());
        if (entry.Has("cullDistance"))
        {
            const float cull = entry["cullDistance"].AsFloat();
            if (std::isfinite(cull) && cull > 0.f)
            {
                settings.cullAfterLastLod = true;
                settings.finalLodCullDistance = std::min(cull, 100000.f);
            }
        }
        objectLods[asset] = std::move(settings);
        const size_t normalizedCount = objectLods[asset].meshes.empty()
            ? objectLods[asset].distances.size() + 1 : objectLods[asset].meshes.size();
        objectLods[asset].distances = GetObjectLodDistances(asset, normalizedCount);
    }
    placements.clear();
    const bool hasPackedPlacements = value["placementsPacked"].IsString() &&
        DecodePackedPlacements(value["placementsPacked"].AsString(), placements);
    const auto& entries = value["placements"];
    if (!hasPackedPlacements) placements.reserve(entries.ArraySize());
    for (size_t i = 0; !hasPackedPlacements && i < entries.ArraySize(); ++i)
    {
        const auto& entry = entries.ArrayAt(i);
        const auto& position = entry["position"];
        if (position.ArraySize() != 3) continue;
        Placement placement;
        if(entry["id"].IsString()) { try { placement.id=std::stoull(entry["id"].AsString()); } catch(...) {} }
        placement.asset = entry["asset"].AsString();
        placement.position = {position.ArrayAt(0).AsFloat(),
            position.ArrayAt(1).AsFloat(), position.ArrayAt(2).AsFloat()};
        const auto& normal = entry["normal"];
        if (normal.ArraySize() == 3)
            placement.normal = {normal.ArrayAt(0).AsFloat(),
                normal.ArrayAt(1).AsFloat(), normal.ArrayAt(2).AsFloat()};
        placement.yawDegrees = entry["yawDegrees"].AsFloat();
        placement.scale = entry.Has("scale") ?
            std::max(0.f, entry["scale"].AsFloat()) : 1.f;
        const auto& stretch = entry["stretch"];
        if (stretch.ArraySize() == 3)
            for (int axis = 0; axis < 3; ++axis)
            {
                const float factor = stretch.ArrayAt(axis).AsFloat();
                placement.stretch[axis] = std::isfinite(factor) ? std::max(0.f, factor) : 1.f;
            }
        if (std::isfinite(placement.position.x) &&
            std::isfinite(placement.position.y) &&
            std::isfinite(placement.position.z) &&
            std::isfinite(placement.scale)) placements.push_back(std::move(placement));
    }
    MarkConfigurationDirty();
    m_preparedRevision=UINT64_MAX; m_prepared.clear(); m_loadedPrepared=false;
    const auto signature = [&] {
        Engine::Serialization::PrefabLoadProfile::Stage stage("placement_restore_signature");
        return GetPlacementSignature();
    }();
    // No placement changes occur between normalization and baked validation.
    // Reuse this signature rather than rebuilding the ID set and hashing again.
    if(value["bakedInstances"].IsString()) LoadPrepared(value["bakedInstances"].AsString(), signature);
}

void TerrainObjectLayer::InstallPrepared(TerrainObjectLayer&& source)
{
    layerName = std::move(source.layerName);
    viewDistance = source.viewDistance;
    lod1Distance = source.lod1Distance;
    lod2Distance = source.lod2Distance;
    lodHysteresis = source.lodHysteresis;
    lodReferenceHeight = source.lodReferenceHeight;
    screenLodSelection = source.screenLodSelection;
    distanceLodOverride = source.distanceLodOverride;
    conformToGround = source.conformToGround;
    farObjects = source.farObjects;
    farImpostors = source.farImpostors;
    keepLodDetail = source.keepLodDetail;
    farImpostorDistance = source.farImpostorDistance;
    allowStretch = source.allowStretch;
    drawNear = source.drawNear;
    minimumDistance = source.minimumDistance;
    if (!drawNear) suppressPrefabRendering = true;
    colliderCellSize = source.colliderCellSize;
    colliderCellRadius = source.colliderCellRadius;
    compoundColliders = source.compoundColliders;
    snapToGround = source.snapToGround;
    screenLod1Pixels = source.screenLod1Pixels;
    screenLod2Pixels = source.screenLod2Pixels;
    screenLodHysteresis = source.screenLodHysteresis;
    shadowDistance = source.shadowDistance;
    farShadowDistance = source.farShadowDistance;
    shadowFadeWidth = source.GetShadowFadeWidth();
    shadowLod = source.shadowLod;
    objectLods = std::move(source.objectLods);
    placements = std::move(source.placements);
    m_prepared = std::move(source.m_prepared);
    m_preparedSignature = source.m_preparedSignature;
    m_preparedSpan = source.m_preparedSpan;
    m_preparedCount = placements.size();
    m_loadedPrepared = source.m_loadedPrepared;
    MarkConfigurationDirty();
    m_preparedData = placements.data();
    m_preparedRevision = GetConfigurationRevision();
}

bool TerrainObjectLayer::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = false;
    ui.ValueLabel("Layer", layerName.c_str());
    // A streamed cell's layer: its object's components (a GrassField edited
    // here) last only while the cell is loaded unless they become the layer
    // name's settings on the TerrainManager.
    TerrainManager* manager = nullptr;
    for (auto* object = Owner ? Owner->Parent : nullptr; object && !manager; object = object->Parent)
        manager = object->GetComponent<TerrainManager>();
    if (manager)
    {
        if (ui.Button("Use as the layer's settings"))
        {
            manager->TakeObjectLayerSettings(*this);
            manager->inspectedObjectLayer = layerName;
            changed = true;
        }
        ui.Tooltip("This layer's distances, shadows and its object's components (e.g. its GrassField) "
            "become the TerrainManager's settings for every cell's layer of this name, saved with "
            "the scene (TerrainManager > Object layer settings).");
    }
    changed |= ui.Checkbox("Conform mesh to ground while upright",
        &conformToGround);
    ui.Tooltip("Shears placement vertices to follow local terrain height without tilting the object's vertical axis. Best for small grass clumps.");
    changed |= ui.Checkbox("Ground cover (always follows sculpting)", &snapToGround);
    ui.Tooltip("Sculpting moves every placement onto the new surface. The object eraser skips this layer unless a prefab is chosen.");
    changed |= ui.Checkbox("Allow stretched placements", &allowStretch);
    if (ui.Checkbox("Draw in loaded cells", &drawNear))
    {
        if (!drawNear) suppressPrefabRendering = true;
        changed = true;
    }
    ui.Tooltip("Off: only the far blocks beyond the loaded cells draw this layer; in the loaded cells its "
        "placements keep their colliders but do not draw (boxes standing in for buildings the cells assemble).");
    changed |= ui.DragFloat("Minimum draw distance", &minimumDistance, 10.f, 0.f, 100000.f);
    ui.Tooltip("Placements nearer the camera than this (m) are not drawn, shadows included; 0 draws them at "
        "any distance. For far stand-ins of things nearer layers draw in detail.");
    ui.Tooltip("Scaling a selected placement along one axis stretches it along that axis (for example a box sized to a building). Off, any scale drag scales the placement evenly.");
    changed |= ui.DragFloat("Collider square size (m)", &colliderCellSize, 1.f, 0.f, 100000.f);
    ui.Tooltip("0: every placement's prefab colliders exist all the time. Otherwise, while playing, only placements in the squares of this size around the game camera have enabled colliders; squares the camera leaves are disabled, then removed.");
    colliderCellSize = std::clamp(colliderCellSize, 0.f, 100000.f);
    if (colliderCellSize > 0.f)
    {
        changed |= ui.SliderInt("Collider squares around the camera", &colliderCellRadius, 0, 8);
        ui.Tooltip("1: the camera's square and the eight around it.");
        colliderCellRadius = std::clamp(colliderCellRadius, 0, 64);
        changed |= ui.Checkbox("Compound colliders", &compoundColliders);
        ui.Tooltip("On: a square's static box colliders become one object per body setting (a compound of the boxes) "
            "instead of one object per collider per placement. Other colliders keep their own objects.");
    }
    changed |= ui.DragFloat("Object view distance (m)", &viewDistance,
        .25f, 1.f, 100000.f);
    ui.Tooltip("Objects beyond this distance are hidden. Distances are measured to each object tile center.");
    viewDistance = std::clamp(viewDistance, 1.f, 100000.f);
    const auto definitions = GetDefinedObjectLods();
    if (definitions.empty()) ui.Label("No terrain object assets defined.");
    for (const auto& [asset, meshes] : definitions)
    {
        ui.ValueLabel("Object asset", asset.c_str());
        auto distances = GetObjectLodDistances(asset, meshes.size());
        std::vector<std::string> labels;
        std::vector<const char*> labelPointers;
        for (size_t i = 0; i < meshes.size(); ++i) labels.push_back("LOD " + std::to_string(i));
        for (const auto& label : labels) labelPointers.push_back(label.c_str());
        const std::string sliderLabel = "Object LOD distances##" + asset;
        if (ui.LodRangeSlider(sliderLabel.c_str(), distances.data(), static_cast<int>(distances.size()), viewDistance, labelPointers.data()))
        {
            objectLods[asset].distances = std::move(distances);
            changed = true;
        }
        {
            const auto found = objectLods.find(asset);
            bool cull = found != objectLods.end() && found->second.cullAfterLastLod;
            const std::string cullLabel = "Hide beyond a distance##" + asset;
            if (ui.Checkbox(cullLabel.c_str(), &cull))
            {
                auto& settings = objectLods[asset];
                settings.cullAfterLastLod = cull;
                if (cull && !(settings.finalLodCullDistance > 0.f)) settings.finalLodCullDistance = viewDistance;
                changed = true;
            }
            ui.Tooltip("The asset's last level is hidden beyond the distance below. With it, TerrainManager's far "
                "blocks also draw this asset as it is out to that distance beyond the loaded cells (building "
                "boxes, cliff pieces); without it only assets with a cheaper last level (trees) draw far away.");
            if (cull)
            {
                auto& settings = objectLods[asset];
                const std::string distanceLabel = "Hide beyond (m)##" + asset;
                changed |= ui.DragFloat(distanceLabel.c_str(), &settings.finalLodCullDistance, 10.f, 1.f, 100000.f);
                settings.finalLodCullDistance = std::clamp(settings.finalLodCullDistance, 1.f, 100000.f);
            }
        }
        const std::string header = "LOD mesh definitions##" + asset;
        if (ui.CollapsingHeader(header.c_str(), false))
        {
            ui.Label("One mesh per LOD, highest detail first (up to 16). Drag segment boundaries to set distances.");
            auto editedMeshes = meshes;
            bool edited = false;
            for (size_t i = 0; i < meshes.size(); ++i)
            {
                char path[1024]{};
                std::memcpy(path, meshes[i].data(), std::min(meshes[i].size(), sizeof(path) - 1));
                const std::string field = labels[i] + " mesh##" + asset;
                if (ui.InputText(field.c_str(), path, sizeof(path)) && path[0])
                { editedMeshes[i] = path; edited = true; }
            }
            const std::string add = "Add LOD##" + asset, remove = "Remove last LOD##" + asset;
            if (meshes.size() < MaximumObjectLods && ui.Button(add.c_str()))
            { editedMeshes.push_back(meshes.back()); edited = true; }
            if (meshes.size() > 1 && ui.Button(remove.c_str()))
            { editedMeshes.pop_back(); edited = true; }
            if (edited)
            {
                auto& settings = objectLods[asset];
                settings.meshes = std::move(editedMeshes);
                settings.distances = std::move(distances);
                settings.distances = GetObjectLodDistances(asset, settings.meshes.size());
                changed = true;
            }
        }
        std::vector<std::string> shadowMeshes;
        if (const auto found = objectLods.find(asset); found != objectLods.end())
            shadowMeshes = found->second.shadowMeshes;
        bool dedicatedShadowMeshes = !shadowMeshes.empty();
        const std::string dedicatedLabel = "Dedicated shadow proxy meshes##" + asset;
        if (ui.Checkbox(dedicatedLabel.c_str(), &dedicatedShadowMeshes))
        {
            auto& settings = objectLods[asset];
            settings.shadowMeshes = dedicatedShadowMeshes ? meshes : std::vector<std::string>{};
            changed = true;
            shadowMeshes = settings.shadowMeshes;
        }
        if (dedicatedShadowMeshes)
        {
            ui.Tooltip("Optional shadow-only proxies. Visible LOD meshes and distances remain unchanged.");
            bool edited = false;
            for (size_t i = 0; i < shadowMeshes.size(); ++i)
            {
                char path[1024]{};
                std::memcpy(path, shadowMeshes[i].data(),
                    std::min(shadowMeshes[i].size(), sizeof(path) - 1));
                const std::string field = "Shadow LOD " + std::to_string(i) +
                    " mesh##" + asset;
                if (ui.InputText(field.c_str(), path, sizeof(path)) && path[0])
                { shadowMeshes[i] = path; edited = true; }
            }
            const std::string add = "Add shadow LOD##" + asset;
            const std::string remove = "Remove shadow LOD##" + asset;
            if (shadowMeshes.size() < MaximumObjectLods && !shadowMeshes.empty() &&
                ui.Button(add.c_str()))
            { shadowMeshes.push_back(shadowMeshes.back()); edited = true; }
            if (shadowMeshes.size() > 1 && ui.Button(remove.c_str()))
            { shadowMeshes.pop_back(); edited = true; }
            if (edited)
            {
                auto& settings = objectLods[asset];
                settings.shadowMeshes = std::move(shadowMeshes);
                changed = true;
            }
        }
    }
    changed |= ui.DragFloat("LOD transition buffer (m)", &lodHysteresis,
        .1f, 0.f, 10.f);
    changed |= ui.DragFloat("LOD reference height (m)", &lodReferenceHeight,
        .5f, 0.f, 500.f);
    ui.Tooltip("The LOD distances are for an object this tall; shorter ones switch proportionally closer (down to a fifth), so every object changes level at about the same size on screen. 0 uses the same distances for all.");
    changed |= ui.DragFloat("Shadow distance (m)", &shadowDistance,
        .25f, 0.f, viewDistance);
    ui.Tooltip("Objects stop casting shadows beyond this distance. Zero disables object shadows. Shadow quality is set in Preferences > Rendering > Realtime Shadows.");
    changed |= ui.DragFloat("Far shadow distance (m)", &farShadowDistance,
        1.f, 0.f, viewDistance);
    ui.Tooltip("Beyond the shadow distance, each prefab's last LOD (a tree's card crown) keeps casting out to this distance, into the far shadow cascade (Preferences > Rendering > Realtime Shadows > Far Shadow Distance). Zero disables.");
    changed |= ui.DragFloat("Prefab shadow fade width (m)", &shadowFadeWidth,
        .25f, 0.f, shadowDistance);
    ui.Tooltip("Fades prefab shadows within the last metres of their range. A wider fade smooths transitions but makes shadows diminish earlier. Zero gives a hard cutoff. Grass tiles use GrassField's distance fade width.");
    changed |= ui.Checkbox("Screen size LOD", &screenLodSelection);
    if(screenLodSelection)
    {
        changed |= ui.Checkbox("Override with authored distances", &distanceLodOverride);
        changed |= ui.DragFloat("LOD 1 pixels", &screenLod1Pixels, 1.f, 1.f, 100000.f);
        changed |= ui.DragFloat("LOD 2 pixels", &screenLod2Pixels, 1.f, 1.f, screenLod1Pixels);
        changed |= ui.DragFloat("Screen LOD hysteresis", &screenLodHysteresis, .01f, 0.f, .49f);
    }
    const char* shadowLods[]={"Distance LODs", "Fixed LOD 0", "Fixed LOD 1", "Fixed LOD 2"};
    int shadowChoice=std::clamp(shadowLod+1,0,3);
    if(ui.Combo("Shadow geometry", &shadowChoice, shadowLods, 4))
    { shadowLod=shadowChoice-1; changed=true; }
    ui.Tooltip("Fixed shadow geometry keeps the canopy silhouette stable as the camera moves. Visible object LODs remain independent. Dedicated shadow proxy meshes (if authored) are shadow-only and use this selection.");
    viewDistance = std::clamp(viewDistance, 1.f, 100000.f);
    lod1Distance = std::clamp(lod1Distance, 0.f, viewDistance);
    lod2Distance = std::clamp(lod2Distance, lod1Distance, viewDistance);
    shadowDistance = std::clamp(shadowDistance, 0.f, viewDistance);
    farShadowDistance = std::clamp(farShadowDistance, 0.f, viewDistance);
    shadowFadeWidth = GetShadowFadeWidth();
    shadowLod = std::clamp(shadowLod, -1, 2);
    const std::string count = "Stored placements: " +
        std::to_string(placements.size());
    ui.Label(count.c_str());
    if (changed) MarkConfigurationDirty();
    return changed;
}
}
