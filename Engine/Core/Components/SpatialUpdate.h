#pragma once
#include "Core/Scene/Object.h"
#include "Core/Rendering/Visibility/RenderSpatialIndex.h"

namespace Engine::Components
{
struct SpatialUpdateRegion
{
    Core::Object* owner=nullptr;
    Core::Object* viewer=nullptr;
    Rendering::RenderBounds bounds{};
};
// Optional scheduling contract for viewer-local scripts. Mutation stays on
// the scene thread; dormant fields participate only in region invalidation.
class SpatialUpdate
{
public:
    virtual ~SpatialUpdate()=default;
    virtual uint64_t SpatialRegionRevision() const=0;
    virtual SpatialUpdateRegion DescribeSpatialRegion()=0;
    virtual bool TickSpatialRegion(bool editor)=0;
    virtual void LeaveSpatialRegion()=0;
};
}
