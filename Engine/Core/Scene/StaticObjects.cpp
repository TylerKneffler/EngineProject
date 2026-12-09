#include "pch.h"
#include "Core/Scene/StaticObjects.h"

#include "Core/Components/Physics/RigidBody.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <algorithm>
#include <cstdio>
#include <mutex>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace Engine::Scene::StaticObjects
{
namespace
{
using Engine::Core::Component;
using Engine::Core::Object;

std::mutex g_sinkMutex;
std::function<void(const std::string&)> g_sink;

// Components that drive their owner's transform (or its bones) every frame.
// Matched by type name so this file does not depend on every such component;
// anything missing here is still caught while playing by MotionWatch.
const char* const MovingComponents[] = {
    "FirstPersonController", "SplineFollower", "TransformConstraint",
    "AnimationManager", "Skeleton", "IKBone", "ChainIK", "TwoBoneIK",
    "GroundedFootIK", "CameraTrack", "SceneCameraLightTrack", "Cloth", "PathCamera"};

template<size_t N>
bool Listed(const char* const (&names)[N], const std::string& type)
{
    return std::any_of(std::begin(names), std::end(names),
        [&](const char* name) { return type == name; });
}

std::string Label(const Object& object)
{
    return "Static object '" + object.name + "'";
}

// Contradictions between the flag and one object's own components and parent.
void AppendContradictions(const Object& object, std::vector<Note>& notes)
{
    if (object.isStatic && object.Parent && !object.Parent->IsStaticInHierarchy())
        notes.push_back({Severity::Warning, "its parent '" + object.Parent->name +
            "' is not static, so moving the parent moves it"});
    for (const Component* component : object.Components)
    {
        if (!component) continue;
        const std::string type = component->GetTypeName();
        if (const auto* body = dynamic_cast<const Engine::Components::RigidBody*>(component))
        {
            if (body->bodyType != "Static")
                notes.push_back({Severity::Warning, "it has a " + body->bodyType +
                    " rigid body, which moves it; set the body type to Static or clear the flag"});
        }
        else if (Listed(MovingComponents, type))
            notes.push_back({Severity::Warning, "its " + type +
                " component moves it; clear the flag or remove the component"});
    }
}

}

void SetWarningSink(std::function<void(const std::string&)> sink)
{
    std::lock_guard<std::mutex> lock(g_sinkMutex);
    g_sink = std::move(sink);
}

void Warn(const std::string& message)
{
    std::function<void(const std::string&)> sink;
    {
        std::lock_guard<std::mutex> lock(g_sinkMutex);
        sink = g_sink;
    }
    if (sink)
    {
        sink(message);
        return;
    }
    std::fprintf(stderr, "[Static] %s\n", message.c_str());
#ifdef _WIN32
    OutputDebugStringA(("[Static] " + message + "\n").c_str());
#endif
}

std::vector<Note> Describe(const Engine::Core::Object& object)
{
    std::vector<Note> notes;
    if (!object.IsStaticInHierarchy()) return notes;
    AppendContradictions(object, notes);
    if (!object.isStatic)
        notes.push_back({Severity::Info, "Static through its parent."});
    return notes;
}

BakeResult BakeForPlay(Engine::Scene::Scene& scene)
{
    BakeResult result;
    const auto warn = [&](const Object& object, const std::string& text)
    {
        result.warnings.push_back(Label(object) + ": " + text + ".");
        Warn(result.warnings.back());
    };
    for (const auto& owned : scene.GetObjects())
    {
        Object* object = owned.get();
        if (!object || object->runtimeOnly || !object->IsStaticInHierarchy()) continue;
        if (object->isStatic) ++result.staticObjects;
        std::vector<Note> notes;
        AppendContradictions(*object, notes);
        for (const Note& note : notes) warn(*object, note.text);
    }
    return result;
}

void MotionWatch::Begin(Engine::Scene::Scene& scene)
{
    m_entries.clear();
    m_next = 0;
    for (const auto& owned : scene.GetObjects())
    {
        const Object* object = owned.get();
        if (!object || object->runtimeOnly || !object->isStatic) continue;
        m_entries.push_back({scene.GetObjectId(object),
            object->transform.GetWorldRevision(), false});
    }
}

void MotionWatch::Check(Engine::Scene::Scene& scene, size_t objectsPerCall)
{
    if (m_entries.empty()) return;
    const size_t count = std::min(objectsPerCall, m_entries.size());
    for (size_t step = 0; step < count; ++step)
    {
        Entry& entry = m_entries[m_next];
        m_next = (m_next + 1) % m_entries.size();
        if (entry.reported) continue;
        const Object* object = scene.FindObjectById(entry.id);
        if (!object) { entry.reported = true; continue; }
        if (object->transform.GetWorldRevision() == entry.revision) continue;
        entry.reported = true;
        Warn(Label(*object) + ": it moved while playing. Something changes its transform "
            "(a script, an animation or a moving parent); clear the flag or stop moving it.");
    }
}
}
