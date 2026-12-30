#include "Core/Serialization/Scene/Object/OldComponents.h"

namespace Engine::Serialization::OldComponents
{
namespace
{
bool Has(const JsonValue& components, const char* type)
{
    for (size_t i = 0; i < components.ArraySize(); ++i) if (components.ArrayAt(i)["type"].AsString() == type) return true;
    return false;
}

// A component of this type with some of another one's entries, under their names now.
JsonValue Taken(const JsonValue& from, const char* type, std::initializer_list<std::pair<const char*, const char*>> names)
{
    JsonValue made = JsonValue::MakeObject().Set("type", JsonValue(type));
    for (const auto& [before, now] : names) if (from.Has(before)) made.Set(now, from[before]);
    return made;
}
bool Filled(const JsonValue& component)
{
    for (size_t i = 0; i < component.ObjectSize(); ++i) if (component.ObjectValue(i).ArraySize()) return true;
    return false;
}
}

std::string Name(const std::string& type)
{
    if (type == "PmxMaterialMorph") return "MaterialPropertyMorph";
    if (type == "VmdSceneTrack") return "SceneCameraLightTrack";
    return type;
}

bool Changed(const std::string& type) { return type == "VmdSceneTrack"; }

JsonValue Current(const JsonValue& source)
{
    if (!Changed(source["type"].AsString())) return source;
    JsonValue migrated = source;
    migrated.Set("type", JsonValue("SceneCameraLightTrack"));
    if (source["interpolationEncoding"].AsString() == "normalized")
        return migrated;
    JsonValue cameras = JsonValue::MakeArray();
    for (size_t i = 0; i < source["cameras"].ArraySize(); ++i)
    {
        JsonValue key = source["cameras"].ArrayAt(i);
        JsonValue controls = JsonValue::MakeArray();
        for (size_t j = 0; j < key["interpolation"].ArraySize(); ++j)
            controls.Push(JsonValue(key["interpolation"].ArrayAt(j).AsFloat() / 127.f));
        key.Set("interpolation", std::move(controls));
        cameras.Push(std::move(key));
    }
    migrated.Set("cameras", std::move(cameras));
    return migrated;
}

bool Gone(const std::string& type) { return type == "RigController" || type == "PmxRigController"; }

std::vector<JsonValue> Split(const JsonValue& components)
{
    std::vector<JsonValue> made;
    for (size_t i = 0; i < components.ArraySize(); ++i)
    {
        const JsonValue& component = components.ArrayAt(i);
        const std::string type = component["type"].AsString();
        if (Gone(type))
        {
            for (const JsonValue& part : {
                Taken(component, "RigConstraints", { { "appends", "appends" }, { "ikChains", "ikChains" }, { "fixedAxes", "fixedAxes" },
                    { "localAxes", "localAxes" }, { "externalParents", "externalParents" } }),
                Taken(component, "RigMorphControls", { { "boneMorphs", "boneMorphs" }, { "impulseMorphs", "impulseMorphs" } }),
                Taken(component, "RigPhysicsBinding", { { "physicsBones", "physicsBones" }, { "physicsJoints", "physicsJoints" } }) })
                if (Filled(part) && !Has(components, part["type"].AsString().c_str())) made.push_back(part);
        }
        // The skeleton bent its bones itself where its mesh was the collider.
        else if (type == "Skeleton" && component["colliderMode"].AsString() == "MeshCollider" && component.Has("meshContactResponseEnabled") &&
            component["meshContactResponseEnabled"].AsBool() && !Has(components, "BoneContactResponse"))
            made.push_back(Taken(component, "BoneContactResponse", { { "meshContactResponseStrength", "strength" }, { "meshContactDamping", "damping" },
                { "meshContactMaxBend", "maxBend" }, { "meshImpactImpulseThreshold", "impactThreshold" }, { "meshIKGroundedGravityScale", "groundedGravityScale" },
                { "meshIKTorqueLimitPerMass", "torqueLimitPerMass" }, { "meshRagdollEnabled", "limp" }, { "meshRagdollGravityStrength", "limpGravity" } }));
    }
    return made;
}
}
