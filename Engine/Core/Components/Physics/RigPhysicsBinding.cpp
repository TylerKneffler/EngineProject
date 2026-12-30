#include "Core/Components/Physics/RigPhysicsBinding.h"
#include "Core/Serialization/JsonVectors.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Inspection/IInspectorUi.h"
#include <cmath>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/matrix_transform.hpp>
namespace Engine::Components {
namespace {
using Engine::Core::Object;
glm::quat MatrixRotation(const glm::mat4& world)
{
    glm::mat3 basis(world);
    for (int axis = 0; axis < 3; ++axis)
        if (glm::length(basis[axis]) > 1e-6f)
            basis[axis] = glm::normalize(basis[axis]);
    if (glm::determinant(basis) < 0.f) basis[0] = -basis[0];
    return glm::normalize(glm::quat_cast(basis));
}

glm::quat WorldRotation(const Object& object)
{
    return MatrixRotation(object.transform.GetWorldMatrix());
}

}
RigPhysicsBinding::RigPhysicsBinding() {
    SetTypeName(COMPONENT_TYPE_NAME(RigPhysicsBinding));
    singlecomponent = true;
}
void RigPhysicsBinding::Start() {
    m_initialized = false;
    m_bodyLookup.clear();
    m_bodyStructureRevision = 0;
    m_bodyConfigurationRevision = 0;
}
RigidBody* RigPhysicsBinding::ResolveBody(const std::string& name) const {
    if (!Owner || name.empty()) return nullptr;
    const uint64_t structureRevision = Owner->GetScene()
        ? Owner->GetScene()->GetStructureRevision() : 0;
    const uint64_t configurationRevision = GetConfigurationRevision();
    if (m_bodyStructureRevision != structureRevision ||
        m_bodyConfigurationRevision != configurationRevision) {
        m_bodyLookup.clear();
        m_bodyStructureRevision = structureRevision;
        m_bodyConfigurationRevision = configurationRevision;
    }
    if (auto found = m_bodyLookup.find(name); found != m_bodyLookup.end())
        return found->second;
    Object* bodyObject = Owner->FindObjectInChildrenByName(name);
    auto* body = bodyObject ? bodyObject->GetComponent<RigidBody>() : nullptr;
    // Missing names can resolve later while a prefab hierarchy is assembled.
    if (body) m_bodyLookup.emplace(name, body);
    return body;
}
void RigPhysicsBinding::Apply() {
    Model* model = Owner ? Owner->GetComponent<Model>() : nullptr;
    if (!model) return;
    if (Owner && !physicsBones.empty())
    {
        for (const auto& binding : physicsBones)
        {
            Object* bone = model->ResolveNode(binding.nodeIndex);
            auto* body = ResolveBody(binding.bodyName);
            if (!bone || !body) continue;
            const glm::mat4 offset = glm::translate(glm::mat4(1.f),
                binding.offsetPosition) * glm::mat4_cast(binding.offsetRotation);
            const glm::mat4 world = bone->transform.GetWorldMatrix() * offset;
            if (!m_initialized)
                body->SetWorldPose(glm::vec3(world[3]), MatrixRotation(world));
            else if (binding.mode == Engine::Model::RigidBodyMotion::SimulatedRotation)
                body->SetWorldPosition(glm::vec3(world[3]));
        }
        m_initialized = true;
    }
}

void RigPhysicsBinding::PostPhysicsUpdate()
{
    Model* model = Owner ? Owner->GetComponent<Model>() : nullptr;
    if (!model) return;
    for (const auto& binding : physicsBones)
    {
        Object* bone = model->ResolveNode(binding.nodeIndex);
        auto* body = ResolveBody(binding.bodyName);
        Object* bodyObject = body ? body->Owner : nullptr;
        if (!bone || !bodyObject) continue;
        const glm::mat4 offset = glm::translate(glm::mat4(1.f),
            binding.offsetPosition) * glm::mat4_cast(binding.offsetRotation);
        const glm::mat4 bodyWorld = bodyObject->transform.GetWorldMatrix();
        const glm::mat4 desiredWorld = bodyWorld * glm::inverse(offset);
        const glm::mat4 parentWorld = bone->Parent
            ? bone->Parent->transform.GetWorldMatrix() : glm::mat4(1.f);
        if (std::abs(glm::determinant(parentWorld)) < 1e-8f) continue;
        if (binding.mode == Engine::Model::RigidBodyMotion::Simulated)
            bone->transform.position = glm::vec3(glm::inverse(parentWorld) *
                glm::vec4(glm::vec3(desiredWorld[3]), 1.f));
        const glm::quat parentRotation = bone->Parent
            ? WorldRotation(*bone->Parent) : glm::quat(1.f, 0.f, 0.f, 0.f);
        bone->transform.rotation = glm::eulerAngles(glm::normalize(
            glm::inverse(parentRotation) * MatrixRotation(desiredWorld)));
    }
}

bool RigPhysicsBinding::DrawProperties(Engine::Core::IInspectorUi& ui) {
    bool changed = Component::DrawProperties(ui);
    const std::string bodies = std::to_string(physicsBones.size());
    const std::string joints = std::to_string(physicsJoints.size());
    ui.ValueLabel("Physics-driven bones", bodies.c_str());
    ui.ValueLabel("Physics joints", joints.c_str());
    return changed;
}
RigPhysicsBinding::JsonValue RigPhysicsBinding::Serialize() const
{
    using namespace Engine::Serialization::JsonVectors;
    Value result = Component::Serialize();
    Value bodies = Value::MakeArray();
    for (const auto& binding : physicsBones)
        bodies.Push(Value::MakeObject()
            .Set("bodyName", Value(binding.bodyName))
            .Set("node", Value(static_cast<int>(binding.nodeIndex)))
            .Set("mode", Value(static_cast<int>(binding.mode)))
            .Set("offsetPosition", Vec3Value(binding.offsetPosition))
            .Set("offsetRotation", QuaternionValue(binding.offsetRotation)));
    result.Set("physicsBones", std::move(bodies));
    Value joints = Value::MakeArray();
    for (const auto& joint : physicsJoints)
        joints.Push(Value::MakeObject()
            .Set("name", Value(joint.name))
            .Set("type", Value(static_cast<int>(joint.type)))
            .Set("bodyA", Value(joint.bodyA))
            .Set("bodyB", Value(joint.bodyB))
            .Set("bodyAName", Value(joint.bodyAName))
            .Set("bodyBName", Value(joint.bodyBName))
            .Set("position", Vec3Value(joint.position))
            .Set("rotation", QuaternionValue(joint.rotation))
            .Set("linearLower", Vec3Value(joint.linearLower))
            .Set("linearUpper", Vec3Value(joint.linearUpper))
            .Set("angularLower", Vec3Value(joint.angularLower))
            .Set("angularUpper", Vec3Value(joint.angularUpper))
            .Set("linearSpring", Vec3Value(joint.linearSpring))
            .Set("angularSpring", Vec3Value(joint.angularSpring))
            .Set("frameAPosition", Vec3Value(joint.frameAPosition))
            .Set("frameARotation", QuaternionValue(joint.frameARotation))
            .Set("frameBPosition", Vec3Value(joint.frameBPosition))
            .Set("frameBRotation", QuaternionValue(joint.frameBRotation)));
    result.Set("physicsJoints", std::move(joints));
    return result;
}

void RigPhysicsBinding::Deserialize(const JsonValue& value)
{
    using namespace Engine::Serialization::JsonVectors;
    Component::Deserialize(value);
    physicsBones.clear();
    physicsJoints.clear();
    for (size_t i = 0; i < value["physicsBones"].ArraySize(); ++i)
    {
        const auto& source = value["physicsBones"].ArrayAt(i);
        auto& binding = physicsBones.emplace_back();
        binding.bodyName = source["bodyName"].AsString();
        binding.nodeIndex = static_cast<unsigned>(source["node"].AsInt());
        binding.mode = static_cast<Engine::Model::RigidBodyMotion>(
            source["mode"].AsInt());
        binding.offsetPosition = ReadVec3(source["offsetPosition"]);
        binding.offsetRotation = ReadQuaternion(source["offsetRotation"]);
    }
    for (size_t i = 0; i < value["physicsJoints"].ArraySize(); ++i)
    {
        const auto& source = value["physicsJoints"].ArrayAt(i);
        auto& joint = physicsJoints.emplace_back();
        joint.name = source["name"].AsString();
        joint.type = static_cast<Engine::Model::PhysicsJointKind>(
            source.Has("type") ? source["type"].AsInt() : 0);
        joint.bodyA = source["bodyA"].AsInt();
        joint.bodyB = source["bodyB"].AsInt();
        joint.bodyAName = source["bodyAName"].AsString();
        joint.bodyBName = source["bodyBName"].AsString();
        joint.position = ReadVec3(source["position"]);
        joint.rotation = ReadQuaternion(source["rotation"]);
        joint.linearLower = ReadVec3(source["linearLower"]);
        joint.linearUpper = ReadVec3(source["linearUpper"]);
        joint.angularLower = ReadVec3(source["angularLower"]);
        joint.angularUpper = ReadVec3(source["angularUpper"]);
        joint.linearSpring = ReadVec3(source["linearSpring"]);
        joint.angularSpring = ReadVec3(source["angularSpring"]);
        joint.frameAPosition = ReadVec3(source["frameAPosition"]);
        joint.frameARotation = ReadQuaternion(source["frameARotation"]);
        joint.frameBPosition = ReadVec3(source["frameBPosition"]);
        joint.frameBRotation = ReadQuaternion(source["frameBRotation"]);
    }
    Start();
}
}
