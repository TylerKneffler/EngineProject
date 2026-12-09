#pragma once
#include "Core/Components/Script.h"
#include "Core/Components/PropertyMacros.h"
#include <string>

class LodCycle;

// ---------------------------------------------------------------------------
// LodReviewPanel: the on-screen controls of the LOD cycle review scene
// (tools/build_lod_cycle_scene.py builds the panel under this object, which
// holds the Canvas). Every frame it reads the panel's objects by name:
//
//   "Review: Slider"   the level scale, LOD 0 at the left to the last level
//                      at the right with a node per level: drag it (or click)
//                      to set the position (it pauses the cycle); between two
//                      nodes objects show that transition part-way. Near a
//                      node it snaps to it. "Review: Slider handle" and
//                      "Review: Slider fill" follow the position.
//   view buttons       "Review: Lit", Levels (LOD heat map), Triangles,
//                      Wireframe, Detail, Coverage, Unlit
//   cycle buttons      "Review: Pause", Restart, Back (-1 s), Forward (+1 s),
//                      Slower, Faster, Objects (on/off), Terrain (on/off)
//
// and writes the state into "Review: Status". Tab hides the panel and gives
// the mouse back to the camera's look; with the panel up the cursor is free
// and WASD still moves (FirstPersonController::pointerReleased). The view
// buttons set Rendering::GameViewRenderMode; stopping Play clears it.
// ---------------------------------------------------------------------------
class LodReviewPanel : public Engine::Core::Script
{
public:
    LodReviewPanel();

    // The object whose FirstPersonController the panel frees the cursor from.
    PROPERTY(Inspector, EditAnywhere, Category = "LOD Review")
    std::string cameraObjectName = "Review camera";
    // The object with the LodCycle script.
    PROPERTY(Inspector, EditAnywhere, Category = "LOD Review")
    std::string cycleObjectName = "LOD cycle";
    // The child object that holds the controls (Tab shows and hides it).
    PROPERTY(Inspector, EditAnywhere, Category = "LOD Review")
    std::string panelObjectName = "Review: Panel";
    PROPERTY(Inspector, EditAnywhere, Category = "LOD Review")
    bool startVisible = true;

    void Start() override;
    void Update() override;
    void Disabled() override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;

private:
    Engine::Core::Object* Find(const std::string& name) const;
    bool Clicked(const char* action);
    void SetText(const char* objectName, const std::string& text);
    void ShowPanel(bool visible);
    void UpdateSlider(LodCycle& cycle);
    LodCycle* Cycle() const;
    bool m_visible = true;
    bool m_tabDown = false;
    bool m_started = false;
    bool m_dragging = false;
};
