#pragma once
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Graphics/IGraphicsContext.h"
#include <glm/glm.hpp>
#include <array>
#include <cstring>
#include <vector>

namespace Engine::Rendering
{
struct AutomaticInstance
{
    glm::vec4 sphere{0};
    glm::uvec4 meta{0}; // object record, maximum resident LOD
    glm::vec4 lod{0};
};
struct InstanceCullConstants
{
    glm::mat4 viewProjection{1};
    glm::vec4 cameraPosition{0};
    glm::uvec4 counts{0};
    glm::ivec4 selection{-1,0,0,0};
    // x: occlusion margin (metres): how far the camera has moved since the
    // GPU depth pyramid's frame; each placement's box grows by it before the
    // occlusion test (InstanceCull.hlsl IsBoxOccluded). 128 bytes in all:
    // the compute root constants and Vulkan's minimum push-constant size.
    glm::vec4 occlusion{0};
};
static_assert(sizeof(InstanceCullConstants) == 128, "InstanceCull.hlsl CullConstants");
// One batch of a job-table cull (InstanceCullJobs.hlsl CullJob): byte offsets
// of its tile records and visible list in the pass's shared (arena) buffers,
// its run of the dispatch's groups, and its own part of the cull constants.
struct InstanceCullJob
{
    uint32_t inputOffset = 0, outputOffset = 0, firstGroup = 0, tiles = 0;
    uint32_t vertexCount = 0, firstVertex = 0, reachEndBits = 0, outputHalf = 0;
    glm::ivec4 selection{0};
};
static_assert(sizeof(InstanceCullJob) == 48, "InstanceCullJobs.hlsl CullJob");
class AutomaticInstanceCache
{
public:
    struct Batch
    {
        std::vector<AutomaticInstance> previousInput;
        std::vector<uint8_t> previousDraw;
        std::vector<glm::uvec4> directRecords;
        std::unique_ptr<Graphics::IGraphicsBuffer> input, output, draw;
        std::unique_ptr<Graphics::IGraphicsBuffer> visibilityReadback;
        bool visibilityReadbackPending=false,completedReadback=false,readbackShadow=false;
        uint32_t completedGpuCandidates=0,readbackLod=0;
        uint64_t readbackViewIdentity=0;
        bool gpu = false;
    };
private:
    struct Slot { uint64_t serial=UINT64_MAX; size_t cursor=0; std::vector<std::unique_ptr<Batch>> batches; };
    std::vector<Slot> m_slots;
public:
    std::vector<AutomaticInstance> scratch;
    Batch& Acquire(Graphics::IGraphicsProvider* provider, bool gpu,
        const std::vector<AutomaticInstance>& instances, const void* drawData,
        uint64_t& uploadBytes)
    {
        auto* contexts=provider->GetContextFactory();
        const auto slotIndex=contexts->GetRecordingFrameSlot();
        const auto serial=contexts->GetRecordingFrameSerial();
        if(m_slots.size()<=slotIndex) m_slots.resize(size_t(slotIndex)+1);
        auto& slot=m_slots[slotIndex];
        if(slot.serial!=serial)
        {
            for (auto& previous : slot.batches)
            {
                if (!previous->visibilityReadbackPending || !previous->visibilityReadback)
                    continue;
                if (!previous->visibilityReadback->IsReadbackReady()) continue;
                if (auto* mapped=static_cast<const uint8_t*>(previous->visibilityReadback->Map()))
                {
                    std::memcpy(&previous->completedGpuCandidates,mapped+sizeof(uint32_t),
                        sizeof(previous->completedGpuCandidates));
                    previous->completedReadback=true;
                    previous->visibilityReadbackPending=false;
                    previous->visibilityReadback->Unmap();
                }
            }
            slot.serial=serial; slot.cursor=0;
        }
        if(slot.batches.size()<=slot.cursor) slot.batches.push_back(std::make_unique<Batch>());
        auto& batch=*slot.batches[slot.cursor++];
        auto* factory=provider->GetBufferFactory();
        if (gpu && !batch.visibilityReadback)
            batch.visibilityReadback=factory->CreateBuffer(
                Graphics::IGraphicsBuffer::Usage::StorageBuffer,
                Graphics::IGraphicsBuffer::AccessMode::Readback,48,nullptr,48);
        const bool changed=batch.gpu!=gpu || batch.previousInput.size()!=instances.size() ||
            std::memcmp(batch.previousInput.data(),instances.data(),instances.size()*sizeof(AutomaticInstance))!=0;
        if(changed || !batch.output)
        {
            const auto bytes=instances.size()*sizeof(AutomaticInstance);
            if(gpu)
            {
                if(!batch.input || batch.input->GetSize()!=bytes)
                    batch.input=factory->CreateBuffer(Graphics::IGraphicsBuffer::Usage::ShaderResource,
                        Graphics::IGraphicsBuffer::AccessMode::Upload,bytes,instances.data(),sizeof(AutomaticInstance));
                else if(auto* mapped=batch.input->Map())
                { std::memcpy(mapped,instances.data(),bytes); batch.input->Unmap(); }
                if(!batch.output || !batch.gpu || batch.output->GetSize()!=(instances.size()+1)*48)
                    batch.output=factory->CreateBuffer(Graphics::IGraphicsBuffer::Usage::StorageBuffer,
                        Graphics::IGraphicsBuffer::AccessMode::Default,(instances.size()+1)*48,nullptr,48);
                uploadBytes+=bytes;
            }
            else
            {
                auto& records=batch.directRecords;
                records.assign((instances.size()+1)*3,glm::uvec4(0));
                for(size_t i=0;i<instances.size();++i) records[(i+1)*3].x=instances[i].meta.x;
                const size_t recordBytes=records.size()*sizeof(glm::uvec4);
                if(!batch.output || batch.gpu || batch.output->GetSize()!=recordBytes)
                    batch.output=factory->CreateBuffer(Graphics::IGraphicsBuffer::Usage::ShaderResource,
                        Graphics::IGraphicsBuffer::AccessMode::Upload,recordBytes,records.data(),48);
                else if(auto* mapped=batch.output->Map())
                { std::memcpy(mapped,records.data(),recordBytes); batch.output->Unmap(); }
                uploadBytes+=records.size()*sizeof(glm::uvec4);
            }
            batch.gpu=gpu; batch.previousInput=instances;
        }
        std::vector<uint8_t> constants(256,0);
        std::memcpy(constants.data(),drawData,16);
        if(batch.previousDraw!=constants || !batch.draw)
        {
            if(!batch.draw) batch.draw=factory->CreateBuffer(Graphics::IGraphicsBuffer::Usage::ConstantBuffer,
                Graphics::IGraphicsBuffer::AccessMode::Upload,256,constants.data());
            else if(auto* mapped=batch.draw->Map())
            { std::memcpy(mapped,constants.data(),256); batch.draw->Unmap(); }
            batch.previousDraw=std::move(constants); uploadBytes+=256;
        }
        return batch;
    }
    static bool ScheduleVisibilityReadback(Graphics::IGraphicsContext* context,
        Batch& batch,uint32_t lod,bool shadow,uint64_t viewIdentity)
    {
        if (!context || !batch.gpu || !batch.output || !batch.visibilityReadback ||
            batch.visibilityReadbackPending ||
            !context->CopyBuffer(batch.output.get(),batch.visibilityReadback.get(),8))
            return false;
        batch.readbackLod=lod; batch.readbackShadow=shadow;
        batch.readbackViewIdentity=viewIdentity; batch.visibilityReadbackPending=true;
        return true;
    }
};
}
