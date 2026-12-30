#pragma once
#include "Core/Serialization/Json.h"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

// Vectors and rotations as JSON lists. What is no such list reads as zero, or as no turn.
namespace Engine::Serialization::JsonVectors
{
using Value = JsonValue;

inline Value Vec3Value(const glm::vec3& vector)
{
    return Value::MakeArray().Push(Value(vector.x)).Push(Value(vector.y))
        .Push(Value(vector.z));
}

inline glm::vec3 ReadVec3(const Value& value)
{
    if (value.ArraySize() != 3) return glm::vec3(0.f);
    return { value.ArrayAt(0).AsFloat(), value.ArrayAt(1).AsFloat(),
        value.ArrayAt(2).AsFloat() };
}

inline Value QuaternionValue(const glm::quat& rotation)
{
    return Value::MakeArray().Push(Value(rotation.x)).Push(Value(rotation.y))
        .Push(Value(rotation.z)).Push(Value(rotation.w));
}

inline glm::quat ReadQuaternion(const Value& value)
{
    if (value.ArraySize() != 4) return { 1.f, 0.f, 0.f, 0.f };
    return glm::normalize(glm::quat(value.ArrayAt(3).AsFloat(),
        value.ArrayAt(0).AsFloat(), value.ArrayAt(1).AsFloat(),
        value.ArrayAt(2).AsFloat()));
}
}
