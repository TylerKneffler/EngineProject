#pragma once

#include "Core/Components/Script.h"
#include <string>

namespace Engine::Components
{
// Writes its object's 2D collision and trigger enters and exits (Script::OnCollisionEnter2D and the rest) to
// the Console as [Physics2D] lines, and counts them: for checking a level's triggers without writing a script.
class Physics2DEventLog final : public Engine::Core::Script
{
public:
    Physics2DEventLog();

    PROPERTY(Inspector, EditAnywhere, Category = "Physics 2D Event Log")
    bool collisions = true;
    PROPERTY(Inspector, EditAnywhere, Category = "Physics 2D Event Log")
    bool triggers = true;

    void OnCollisionEnter2D(const Engine::Physics2D::Contact2D& contact) override;
    void OnCollisionExit2D(const Engine::Physics2D::Contact2D& contact) override;
    void OnTriggerEnter2D(const Engine::Physics2D::Contact2D& contact) override;
    void OnTriggerExit2D(const Engine::Physics2D::Contact2D& contact) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;

    int enters = 0, exits = 0;
    std::string last;

private:
    void Write(const char* what, const Engine::Physics2D::Contact2D& contact, bool enter);
};
}
