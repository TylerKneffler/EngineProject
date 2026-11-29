#include "Scripts/Utilities/PerformanceOverlayView.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Serialization/SceneSerializer.h"

PerformanceOverlayView::PerformanceOverlayView()
{
    SetTypeName(COMPONENT_TYPE_NAME(PerformanceOverlayView));
}

namespace
{
struct PerformanceOverlayViewRegistration
{
    PerformanceOverlayViewRegistration()
    {
        Engine::Serialization::RegisterComponentType<PerformanceOverlayView>("PerformanceOverlayView");
    }
};
PerformanceOverlayViewRegistration g_performanceOverlayViewRegistration;
}

bool PerformanceOverlayView::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    ui.Tooltip("The game's FPS and frame-time overlay shows while this object is enabled; F3 in the game toggles it.");
    return false;
}
