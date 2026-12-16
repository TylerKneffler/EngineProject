#include "Core/Components/Utilities/PerformanceOverlayView.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Serialization/SceneSerializer.h"

PerformanceOverlayView::PerformanceOverlayView()
{
    SetTypeName(COMPONENT_TYPE_NAME(PerformanceOverlayView));
    RegisterField("scale", scale);
}

bool PerformanceOverlayView::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    ui.Tooltip("The game's FPS and frame-time overlay shows while this object is enabled; F3 in the game toggles it.");
    return false;
}
