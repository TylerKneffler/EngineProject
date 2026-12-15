#include "Core/Components/Lighting/ReflectionProbe.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"
#include <cstdio>

namespace Engine::Components
{
ReflectionProbe::ReflectionProbe()
{
    SetTypeName(COMPONENT_TYPE_NAME(ReflectionProbe));
    singlecomponent=true;
    RegisterField("size",size);
    RegisterField("fadeDistance",fadeDistance);
    RegisterField("captureOffset",captureOffset);
    RegisterField("intensity",intensity);
    RegisterField("boxProjection",boxProjection);
    RegisterField("resolution",resolution);
    RegisterField("cubemap",cubemap);
}

uint32_t ReflectionProbe::FaceResolution() const
{
    return resolution>=256 ? 256u : resolution>=128 ? 128u : 64u;
}

glm::vec3 ReflectionProbe::CapturePosition() const
{
    if(!Owner) return captureOffset;
    return glm::vec3(Owner->transform.GetWorldMatrix()*glm::vec4(captureOffset,1.f));
}

bool ReflectionProbe::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed=ui.DragFloat3("Size",&size.x,.1f,.01f,10000.f);
    ui.Tooltip("The box that uses this probe. Fit it to the room's walls.");
    changed=ui.DragFloat("Fade Distance",&fadeDistance,.05f,0.f,1000.f)||changed;
    ui.Tooltip("Metres outside the box over which the probe fades out.");
    changed=ui.DragFloat3("Capture Offset",&captureOffset.x,.05f,-10000.f,10000.f)||changed;
    ui.Tooltip("Where the environment is captured from, relative to the object.");
    changed=ui.DragFloat("Intensity",&intensity,.01f,0.f,16.f)||changed;
    changed=ui.Checkbox("Box Projection",&boxProjection)||changed;
    ui.Tooltip("Reflections line up with the walls of the box. Turn off outdoors.");
    const char* const names[]={"64","128","256"};
    int selected=FaceResolution()==256u ? 2 : FaceResolution()==128u ? 1 : 0;
    if(ui.Combo("Resolution",&selected,names,3))
    { resolution=64<<selected; changed=true; }
    ui.Tooltip("Pixels along one cube face. Bake again to capture at the new size.");
    char path[512]{};
    std::snprintf(path,sizeof(path),"%s",cubemap.c_str());
    if(ui.InputText("Cubemap (.hdr)",path,sizeof(path)))
    { cubemap=path; changed=true; }
    ui.DisabledLabel(cubemap.empty() ?
        "Not baked. Run Rendering > Lighting > Bake Reflection Probes." :
        "Bake again after changing the surroundings.");
    return changed;
}
}
