#include "Core/Components/Physics2D/Physics2DEventLog.h"
#include "Core/Diagnostics/EngineLog.h"
#include "Core/Inspection/IInspectorUi.h"
#include <cstdio>

namespace Engine::Components
{
Physics2DEventLog::Physics2DEventLog()
{
    SetTypeName(COMPONENT_TYPE_NAME(Physics2DEventLog));
    RegisterField("collisions", collisions);
    RegisterFieldTooltip("collisions", "Log collision enters and exits.");
    RegisterField("triggers", triggers);
    RegisterFieldTooltip("triggers", "Log trigger enters and exits.");
}

void Physics2DEventLog::Write(const char* what, const Engine::Physics2D::Contact2D& contact, bool enter)
{
    enter ? ++enters : ++exits;
    char where[96] = "";
    if (enter && !contact.trigger)
        std::snprintf(where, sizeof(where), " at %.2f,%.2f, normal %.2f,%.2f", contact.point.x, contact.point.y,
            contact.normal.x, contact.normal.y);
    last = std::string(what) + " " + (contact.other ? contact.other->name : std::string("(removed)")) + where;
    Engine::Core::EngineLog(Engine::Core::EngineLogLevel::Info,
        "[Physics2D] " + (Owner ? Owner->name : std::string()) + ": " + last);
}

void Physics2DEventLog::OnCollisionEnter2D(const Engine::Physics2D::Contact2D& contact)
{
    if (collisions) Write("collision enter with", contact, true);
}

void Physics2DEventLog::OnCollisionExit2D(const Engine::Physics2D::Contact2D& contact)
{
    if (collisions) Write("collision exit from", contact, false);
}

void Physics2DEventLog::OnTriggerEnter2D(const Engine::Physics2D::Contact2D& contact)
{
    if (triggers) Write("trigger enter with", contact, true);
}

void Physics2DEventLog::OnTriggerExit2D(const Engine::Physics2D::Contact2D& contact)
{
    if (triggers) Write("trigger exit from", contact, false);
}

bool Physics2DEventLog::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = ui.Checkbox("Collisions", &collisions);
    changed = ui.Checkbox("Triggers", &triggers) || changed;
    char text[64];
    std::snprintf(text, sizeof(text), "%d enters, %d exits", enters, exits);
    ui.Label(text);
    if (!last.empty()) ui.DisabledLabel(("Last: " + last).c_str());
    return changed;
}
}
