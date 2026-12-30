#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/ControlRigBones.h"
#include "Core/Components/Animation/ControlRigBuilder.h"
#include "Core/Components/Animation/SpriteRigBuilder.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/RigConstraints.h"
#include "Core/Components/Animation/RigMorphControls.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Materials/MaterialPropertyMorph.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Sprite/SpriteWarp.h"
#include "Core/Model/Animation/AnimationCurve.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>
#include <unordered_set>

namespace Engine::Components
{
namespace
{
using Engine::Core::Object;
using JsonValue = Engine::Serialization::JsonValue;
const glm::quat Unturned(1.f, 0.f, 0.f, 0.f);

glm::quat MatrixRotation(const glm::mat4& world)
{
    glm::mat3 basis(world);
    for (int axis = 0; axis < 3; ++axis)
        if (glm::length(basis[axis]) > 1e-6f) basis[axis] = glm::normalize(basis[axis]);
    if (glm::determinant(basis) < 0.f) basis[0] = -basis[0];
    return glm::normalize(glm::quat_cast(basis));
}

float MatrixScale(const glm::mat4& world)
{
    const float scale = glm::length(glm::vec3(world[1]));
    return std::isfinite(scale) && scale > 1e-8f ? scale : 1.f;
}

// A turn, more or less of it: 2 is twice as far, -1 the other way.
glm::quat Turn(const glm::vec3& degrees, float amount)
{
    glm::quat turn = glm::quat(glm::radians(degrees));
    if (turn.w < 0.f) turn = -turn;
    const float angle = glm::angle(turn);
    return angle < 1e-6f ? Unturned : glm::angleAxis(angle * amount, glm::axis(turn));
}

template<class Visit> void EachObject(Object* object, const Visit& visit)
{
    if (!object) return;
    visit(*object);
    for (auto* child : object->Children) EachObject(child, visit);
}

// Scene XML reads text such as "1" back as a number.
std::string Text(const JsonValue& value)
{
    if (value.IsNumber())
    {
        std::string text = std::to_string(value.AsDouble());
        while (text.back() == '0') text.pop_back();
        if (text.back() == '.') text.pop_back();
        return text;
    }
    if (value.IsBool()) return value.AsBool() ? "true" : "false";
    return value.IsString() ? value.AsString() : std::string();
}
JsonValue Floats(std::initializer_list<float> values)
{
    JsonValue list = JsonValue::MakeArray();
    for (const float value : values) list.Push(JsonValue(value));
    return list;
}
JsonValue Vector(const glm::vec3& value) { return Floats({ value.x, value.y, value.z }); }
glm::vec3 Vector(const JsonValue& value, const glm::vec3& missing)
{
    return value.ArraySize() == 3 ? glm::vec3(value.ArrayAt(0).AsFloat(), value.ArrayAt(1).AsFloat(), value.ArrayAt(2).AsFloat()) : missing;
}
float Number(const JsonValue& value, float missing) { return value.IsNumber() ? value.AsFloat() : missing; }
bool Flag(const JsonValue& value, bool missing) { return value.IsBool() ? value.AsBool() : missing; }

constexpr const char* ParameterKinds[]{ "Slider", "Toggle", "Choice" };
constexpr const char* ControlKinds[]{ "Slider", "Toggle", "Bone" };
constexpr const char* DriverTargets[]{ "Morph", "Bone", "IkSwitch" };
constexpr const char* DriverSources[]{ "Parameter", "BoneAngle" };
constexpr const char* RigUses[]{ "ControlClips", "Always", "Never" };
constexpr const char* AngleAxes[]{ "X", "Y", "Z", "Bend" };
template<class Enum, size_t Count> Enum Named(const char* const (&names)[Count], const std::string& name)
{
    for (size_t i = 0; i < Count; ++i) if (name == names[i]) return static_cast<Enum>(i);
    return static_cast<Enum>(0);
}

void Write(JsonValue& value, const ControlRig::Anchor& anchor)
{
    value.Set("bone", JsonValue(anchor.bone));
    value.Set("offset", Vector(anchor.offset));
    value.Set("rotation", Vector(anchor.rotation));
    value.Set("followRotation", JsonValue(anchor.followRotation));
    if (anchor.followRotation)
        value.Set("boneRest", Floats({ anchor.boneRest.x, anchor.boneRest.y, anchor.boneRest.z, anchor.boneRest.w }));
}
void Read(const JsonValue& value, glm::quat& rotation)
{
    if (value.ArraySize() != 4) return;
    const glm::quat read(value.ArrayAt(3).AsFloat(), value.ArrayAt(0).AsFloat(), value.ArrayAt(1).AsFloat(), value.ArrayAt(2).AsFloat());
    if (glm::length(read) > 1e-4f) rotation = glm::normalize(read);
}
void Read(const JsonValue& value, ControlRig::Anchor& anchor)
{
    anchor.bone = Text(value["bone"]);
    anchor.offset = Vector(value["offset"], anchor.offset);
    anchor.rotation = Vector(value["rotation"], anchor.rotation);
    anchor.followRotation = Flag(value["followRotation"], false);
    Read(value["boneRest"], anchor.boneRest);
}
bool Same(const glm::vec3& a, const glm::vec3& b) { return glm::distance(a, b) < 1e-5f; }
}

ControlRig::ControlRig()
{
    SetTypeName(COMPONENT_TYPE_NAME(ControlRig));
    RegisterField("turnDegrees", turnDegrees);
    RegisterField("turnRoundness", turnRoundness);
    singlecomponent = true;
}

ControlRig::~ControlRig() = default;

void ControlRig::Start()
{
    if (m_ownRig) m_ownRig->Forget();
    m_rigWeight = 1.f;
    m_bones.clear();
    m_correctives.clear();
    m_morphs.clear();
    m_animated.clear();
    m_set.clear();
    m_amounts.clear();
    m_bound = m_sampled = false;
}

Model* ControlRig::ResolveModel() const { return Owner ? Owner->GetComponent<Model>() : nullptr; }

// ---- Values ------------------------------------------------------------------
ControlRig::Parameter* ControlRig::FindParameter(const std::string& name)
{
    for (auto& parameter : parameters) if (parameter.name == name) return &parameter;
    return nullptr;
}
const ControlRig::Parameter* ControlRig::FindParameter(const std::string& name) const
{ return const_cast<ControlRig*>(this)->FindParameter(name); }
ControlRig::Panel* ControlRig::FindPanel(const std::string& name)
{
    for (auto& panel : panels) if (panel.name == name) return &panel;
    return nullptr;
}
const ControlRig::Panel* ControlRig::FindPanel(const std::string& name) const
{ return const_cast<ControlRig*>(this)->FindPanel(name); }

float ControlRig::ValueOf(const Parameter& parameter) const
{
    if (const auto set = m_set.find(parameter.name); set != m_set.end()) return set->second;
    if (const auto animated = m_animated.find(parameter.name); animated != m_animated.end()) return animated->second;
    return parameter.value;
}
float ControlRig::GetValue(const std::string& name) const
{
    const auto* parameter = FindParameter(name);
    return parameter ? ValueOf(*parameter) : 0.f;
}
bool ControlRig::SetValue(const std::string& name, float value)
{
    const auto* parameter = FindParameter(name);
    if (!parameter || !std::isfinite(value)) return false;
    if (parameter->kind != ParameterKind::Slider) value = std::round(value);
    m_set[name] = std::clamp(value, std::min(parameter->minimum, parameter->maximum), std::max(parameter->minimum, parameter->maximum));
    return true;
}

std::pair<std::string, float> ControlRig::Mirrored(const std::string& name, float value) const
{
    const auto* parameter = FindParameter(name);
    if (!parameter) return { name, value };
    return { parameter->mirror.empty() ? name : parameter->mirror, parameter->mirrorFlips ? parameter->minimum + parameter->maximum - value : value };
}

// ---- Expressions ---------------------------------------------------------------
ControlRig::Expression* ControlRig::FindExpression(const std::string& name)
{
    for (auto& expression : expressions) if (expression.name == name) return &expression;
    return nullptr;
}
const ControlRig::Expression* ControlRig::FindExpression(const std::string& name) const
{ return const_cast<ControlRig*>(this)->FindExpression(name); }

std::vector<std::pair<std::string, float>> ControlRig::Blend(const std::vector<std::pair<std::string, float>>& amounts) const
{
    std::vector<std::pair<std::string, float>> values;
    for (const auto& [name, amount] : amounts)
        if (const auto* expression = FindExpression(name))
            for (const auto& [parameterName, target] : expression->values)
                if (const auto* parameter = FindParameter(parameterName))
                {
                    auto found = std::find_if(values.begin(), values.end(), [&](const auto& item) { return item.first == parameterName; });
                    if (found == values.end()) found = values.insert(values.end(), { parameterName, parameter->value });
                    found->second += (target - parameter->value) * amount;
                }
    for (auto& [name, value] : values)
        if (const auto* parameter = FindParameter(name)) value = std::clamp(value, std::min(parameter->minimum, parameter->maximum), std::max(parameter->minimum, parameter->maximum));
    return values;
}

bool ControlRig::SetExpression(const std::string& name, float amount)
{
    if (!FindExpression(name) || !std::isfinite(amount)) return false;
    std::vector<std::pair<std::string, float>> amounts(m_amounts.begin(), m_amounts.end());
    for (const auto& [parameter, value] : Blend(amounts)) m_set.erase(parameter);
    if (amount == 0.f) m_amounts.erase(name);
    else m_amounts[name] = amount;
    amounts.assign(m_amounts.begin(), m_amounts.end());
    for (const auto& [parameter, value] : Blend(amounts)) SetValue(parameter, value);
    return true;
}

float ControlRig::GetExpression(const std::string& name) const
{
    const auto found = m_amounts.find(name);
    return found == m_amounts.end() ? 0.f : found->second;
}

bool ControlRig::SaveExpression(const std::string& name)
{
    std::vector<std::pair<std::string, float>> values;
    for (const auto& parameter : parameters)
        if (const float value = ValueOf(parameter); std::abs(value - parameter.value) > 1e-4f) values.emplace_back(parameter.name, value);
    if (name.empty() || values.empty()) return false;
    auto* expression = FindExpression(name);
    if (!expression) { expression = &expressions.emplace_back(); expression->name = name; }
    expression->values = std::move(values);
    // The values of now are this expression's, not a blend's.
    m_amounts.clear();
    MarkConfigurationDirty();
    return true;
}

float ControlRig::ToHandle(const Parameter& parameter, float value)
{
    const float minimum = parameter.minimum, maximum = parameter.maximum;
    if (maximum <= minimum) return 0.f;
    const float place = minimum < 0.f && maximum > 0.f ? (value >= 0.f ? value / maximum : value / -minimum)
        : (value - minimum) / (maximum - minimum) * 2.f - 1.f;
    return std::clamp(place, -1.f, 1.f);
}
float ControlRig::FromHandle(const Parameter& parameter, float place)
{
    const float minimum = parameter.minimum, maximum = parameter.maximum;
    place = std::clamp(place, -1.f, 1.f);
    return minimum < 0.f && maximum > 0.f ? (place >= 0.f ? place * maximum : place * -minimum)
        : minimum + (place + 1.f) * .5f * (maximum - minimum);
}

float ControlRig::Evaluate(const Driver& driver, float value)
{
    const auto& keys = driver.keys;
    if (keys.empty()) return value;
    if (value <= keys.front().x) return keys.front().y;
    for (size_t i = 1; i < keys.size(); ++i)
        if (value <= keys[i].x)
        {
            const float span = keys[i].x - keys[i - 1].x;
            return span <= 1e-6f ? keys[i].y : glm::mix(keys[i - 1].y, keys[i].y, (value - keys[i - 1].x) / span);
        }
    return keys.back().y;
}

float ControlRig::Amount(const Driver& driver, float value, const Parameter* gate, float gateValue) const
{
    float amount = Evaluate(driver, value) * influence;
    if (gate) amount *= std::clamp(gateValue / (gate->maximum != 0.f ? gate->maximum : 1.f), 0.f, 1.f);
    return std::isfinite(amount) ? amount : 0.f;
}

float ControlRig::Sample(const Parameter& parameter, const Engine::Model::AnimationClip::ComponentMorphTrack& track, float time)
{
    if (parameter.kind == ParameterKind::Slider || track.times.empty()) return Engine::Model::AnimationCurve::Sample(track, time);
    const auto next = std::upper_bound(track.times.begin(), track.times.end(), time + 1e-4f);
    return track.weights[next == track.times.begin() ? 0 : next - track.times.begin() - 1];
}

void ControlRig::Offset::Add(const Driver& driver, float amount)
{
    position += driver.position * amount;
    rotation = glm::normalize(rotation * Turn(driver.rotation, amount));
    scale *= glm::mix(glm::vec3(1.f), driver.scale, amount);
}

float ControlRig::Angle(const glm::quat& rotation, const glm::quat& rest, AngleAxis axis)
{
    glm::quat turn = glm::normalize(glm::inverse(rest) * rotation);
    if (turn.w < 0.f) turn = -turn;
    if (axis == AngleAxis::Bend) return glm::degrees(2.f * std::acos(std::clamp(turn.w, -1.f, 1.f)));
    const float along = axis == AngleAxis::X ? turn.x : axis == AngleAxis::Y ? turn.y : turn.z;
    return glm::degrees(2.f * std::atan2(along, turn.w));
}

void ControlRig::Watch(Driver& driver, const std::string& name) const
{
    driver.source = DriverSource::BoneAngle;
    driver.sourceBone = name;
    const auto* bone = FindBone(name);
    if (!bone) return;
    driver.sourceRest = glm::normalize(glm::quat(bone->transform.rotation));
    EachObject(Owner, [&](Object& object)
    {
        const auto* skeleton = object.GetComponent<Skeleton>();
        if (!skeleton) return;
        const auto& joints = skeleton->ResolveJoints();
        const auto index = [&](const Object* wanted) { return static_cast<size_t>(std::find(joints.begin(), joints.end(), wanted) - joints.begin()); };
        const size_t own = index(bone), parent = index(bone->Parent);
        const auto& binds = skeleton->inverseBindMatrices;
        if (own < std::min(joints.size(), binds.size()) && parent < std::min(joints.size(), binds.size()))
            driver.sourceRest = MatrixRotation(binds[parent] * glm::inverse(binds[own]));
    });
}

float ControlRig::SourceAngle(const Driver& driver) const
{
    const auto* bone = FindBone(driver.sourceBone);
    return bone ? Angle(glm::quat(bone->transform.rotation), driver.sourceRest, driver.sourceAxis) : 0.f;
}

// ---- Pose --------------------------------------------------------------------
void ControlRig::Bind()
{
    const uint64_t structure = Owner && Owner->GetScene() ? Owner->GetScene()->GetStructureRevision() : 0;
    if (m_bound && m_boundStructure == structure && m_boundConfiguration == GetConfigurationRevision() &&
        m_bindings.size() == drivers.size()) return;
    m_bound = true;
    m_boundStructure = structure;
    m_boundConfiguration = GetConfigurationRevision();
    m_bindings.assign(drivers.size(), {});
    m_meshDrivers.clear();
    m_morphOwners.clear();
    m_drivesSwitches = m_watchesBones = false;
    std::unordered_map<std::string, std::vector<std::pair<Mesh*, size_t>>> morphs;
    std::unordered_set<Object*> objects;
    std::unordered_set<Mesh*> meshes;
    EachObject(Owner, [&](Object& object)
    {
        objects.insert(&object);
        if (auto* mesh = object.GetComponent<Mesh>(); mesh && mesh->HasMorphTargets())
        {
            meshes.insert(mesh);
            const auto& targets = mesh->GetMorphTargets();
            for (size_t i = 0; i < targets.size(); ++i) morphs[targets[i].name].emplace_back(mesh, i);
        }
        if (object.GetComponent<MaterialPropertyMorph>() || object.GetComponent<RigMorphControls>() || object.GetComponent<SpriteWarp>())
            m_morphOwners.push_back(&object);
    });
    for (size_t i = 0; i < drivers.size(); ++i)
    {
        const auto& driver = drivers[i];
        auto& binding = m_bindings[i];
        binding.parameter = FindParameter(driver.parameter);
        if (!driver.gate.empty()) binding.gate = FindParameter(driver.gate);
        if (driver.source == DriverSource::BoneAngle)
        {
            binding.watched = FindBone(driver.sourceBone);
            m_watchesBones = m_watchesBones || binding.watched;
        }
        if (driver.kind == DriverTarget::Bone) binding.bone = FindBone(driver.target);
        else if (driver.kind == DriverTarget::IkSwitch) m_drivesSwitches = true;
        else if (const auto found = morphs.find(driver.target); found != morphs.end())
            for (const auto& [mesh, morph] : found->second) m_meshDrivers[mesh].emplace_back(i, morph);
    }
    // What the scene no longer has must not be touched again.
    for (auto* poses : { &m_bones, &m_correctives })
        for (auto it = poses->begin(); it != poses->end();) it = objects.count(it->first) ? std::next(it) : poses->erase(it);
    for (auto it = m_morphs.begin(); it != m_morphs.end();) it = meshes.count(it->first) ? std::next(it) : m_morphs.erase(it);
    BindOwnRig();
}

// ---- The character's own rig -----------------------------------------------------
void ControlRig::BindOwnRig()
{
    const glm::vec3 space[3]{ rigPosition, rigRotation, glm::vec3(rigScale) };
    std::shared_ptr<const Engine::Model::BoneRig> file;
    m_ownRigProblem.clear();
    m_ownRigMissing.clear();
    m_rigProperties.clear();
    if (!rigFile.empty()) file = Engine::Model::BoneRig::Load(Mesh::ResolveFilePath(rigFile), m_ownRigProblem);
    if (!file || !Owner) { m_ownRig.reset(); return; }
    if (!m_ownRig || m_ownRig->Pose().SharedRig() != file || !std::equal(space, space + 3, m_ownRigSpace))
    {
        // Another file: what the old one put on the bones comes off with it.
        if (m_ownRig && Owner->GetScene()) m_ownRig->Restore(false);
        m_ownRig = std::make_unique<ControlRigBones>(file, ControlRigBones::Space{ glm::dvec3(rigPosition),
            glm::dquat(glm::quat(glm::radians(rigRotation))), rigScale > 0.f ? rigScale : 1.f });
        std::copy(space, space + 3, m_ownRigSpace);
    }
    m_ownRig->Bind(*Owner, ResolveModel(), &m_ownRigMissing);
    for (size_t i = 0; i < parameters.size(); ++i)
        if (!parameters[i].rigProperty.empty())
            if (const int property = file->FindProperty(file->FindBone(parameters[i].rigBone), parameters[i].rigProperty); property >= 0)
                m_rigProperties.emplace_back(i, static_cast<size_t>(property));
}

ControlRigBones* ControlRig::OwnRig()
{
    Bind();
    return m_ownRig.get();
}

void ControlRig::RunOwnRig()
{
    if (!m_ownRig) return;
    for (const auto& [parameter, property] : m_rigProperties)
    {
        const float value = ValueOf(parameters[parameter]);
        const bool whole = m_ownRig->Rig().properties[property].kind != Engine::Model::BoneRig::PropertyKind::Float;
        m_ownRig->Properties()[property] = whole ? std::round(value) : value;
    }
    const float used = rigUse == RigUse::Never ? 0.f : rigUse == RigUse::Always ? 1.f : m_rigWeight;
    m_ownRig->Apply(std::clamp(used * influence, 0.f, 1.f), keepEdits && !m_sampled);
}

bool ControlRig::KeysOnlyControls(const Engine::Model::AnimationClip& clip) const
{
    const auto* own = OwnRig();
    const auto* model = ResolveModel();
    if (!own || !model) return false;
    const auto& nodes = model->ResolveNodes();
    bool any = false;
    for (const auto& channel : clip.channels)
    {
        if (!channel.targetMesh.empty() || channel.path == Engine::Model::AnimationChannel::Path::Weights) continue;
        const int bone = channel.nodeIndex < nodes.size() ? own->FindBone(nodes[channel.nodeIndex]) : -1;
        if (bone >= 0 && !own->TakesInput(bone)) return false;
        any = any || bone >= 0;
    }
    return any;
}

std::string ControlRig::FindRigFile() const
{
    if (!rigFile.empty() || !Owner) return rigFile;
    const auto* skeleton = Owner->GetComponent<Skeleton>();
    if (!skeleton || skeleton->rigPath.empty()) return {};
    namespace fs = std::filesystem;
    const fs::path folder = fs::u8path(skeleton->rigPath).parent_path();
    std::string found;
    std::error_code ignored;
    for (const auto& entry : fs::directory_iterator(fs::u8path(Mesh::ResolveFilePath(skeleton->rigPath)).parent_path(), ignored))
        if (entry.path().extension() == ".controlrig")
        {
            if (!found.empty()) return {};
            found = (folder / entry.path().filename()).generic_u8string();
        }
    return found;
}

bool ControlRig::IsOwnControlShown(int bone) const
{
    if (!m_ownRig || !m_ownRig->BoneObject(bone) || m_ownRig->Pose().IsHidden(bone)) return false;
    const auto& control = m_ownRig->Rig().bones[bone].control;
    if (const glm::dvec3 size = glm::abs(m_ownRig->Pose().ShapeSize(bone)); control.shape >= 0 && std::max({ size.x, size.y, size.z }) < 1e-6) return false;
    if (control.shape < 0 && (m_ownRig->HasShapes() || !m_ownRig->TakesInput(bone))) return false;
    bool grouped = false;
    for (const auto& collection : control.collections)
        if (const auto* panel = FindPanel(collection)) { if (panel->visible) return true; grouped = true; }
    return !grouped;
}

glm::mat4 ControlRig::OwnControlMatrix(int bone) const
{
    const auto& control = m_ownRig->Rig().bones[bone].control;
    if (control.shape < 0)
        return glm::scale(m_ownRig->BoneObject(bone)->transform.GetWorldMatrix(), glm::vec3(static_cast<float>(m_ownRig->Rig().bones[bone].length)));
    const auto* object = control.at >= 0 ? m_ownRig->BoneObject(control.at) : nullptr;
    if (!object) object = m_ownRig->BoneObject(bone);
    glm::mat4 matrix = glm::translate(object->transform.GetWorldMatrix(), glm::vec3(control.offset));
    matrix *= glm::mat4_cast(glm::quat(glm::radians(glm::vec3(control.turn))));
    return glm::scale(matrix, glm::vec3(m_ownRig->Pose().ShapeSize(bone)));
}

bool ControlRig::HasOffsets() const { return !m_bones.empty() || !m_correctives.empty() || (m_ownRig && m_ownRig->IsApplied()); }

void ControlRig::UpdateAmounts()
{
    Bind();
    for (size_t i = 0; i < drivers.size(); ++i)
    {
        auto& binding = m_bindings[i];
        if (binding.watched) continue; // UpdateAngles
        binding.amount = 0.f;
        if (!binding.parameter || (!drivers[i].gate.empty() && !binding.gate)) continue;
        binding.amount = Amount(drivers[i], ValueOf(*binding.parameter), binding.gate, binding.gate ? ValueOf(*binding.gate) : 0.f);
    }
}

bool ControlRig::UpdateAngles()
{
    if (!m_watchesBones) return false;
    bool changed = false;
    for (size_t i = 0; i < drivers.size(); ++i)
    {
        auto& binding = m_bindings[i];
        if (!binding.watched) continue;
        const float amount = !drivers[i].gate.empty() && !binding.gate ? 0.f :
            Amount(drivers[i], Angle(glm::quat(binding.watched->transform.rotation), drivers[i].sourceRest, drivers[i].sourceAxis),
                binding.gate, binding.gate ? ValueOf(*binding.gate) : 0.f);
        changed = changed || std::abs(amount - binding.amount) > 1e-5f;
        binding.amount = amount;
    }
    return changed;
}

void ControlRig::AddMorphs(const Mesh& mesh, std::vector<float>& weights) const
{
    const auto found = m_meshDrivers.find(const_cast<Mesh*>(&mesh));
    if (found == m_meshDrivers.end()) return;
    for (const auto& [driver, morph] : found->second)
        if (morph < weights.size()) weights[morph] += m_bindings[driver].amount;
    if (clampMorphs)
        for (const auto& [driver, morph] : found->second)
            if (morph < weights.size() && m_bindings[driver].amount != 0.f) weights[morph] = std::clamp(weights[morph], 0.f, 1.f);
}

void ControlRig::SetAnimatedValues(std::unordered_map<std::string, float> values, float rigWeight)
{
    m_rigWeight = rigWeight;
    m_animated = std::move(values);
    m_sampled = true;
    UpdateAmounts();
}

void ControlRig::DriveMorphs(Mesh& mesh, std::vector<float>& weights)
{
    if (m_meshDrivers.find(&mesh) == m_meshDrivers.end()) { m_morphs.erase(&mesh); return; }
    auto& last = m_morphs[&mesh];
    // A mesh the animation leaves alone passes its own weights, ours included.
    if (last.output != weights || last.input.size() != weights.size()) last.input = weights;
    else weights = last.input;
    AddMorphs(mesh, weights);
    last.output = weights;
}

void ControlRig::FeedMorphComponents()
{
    if (!m_morphOwners.empty())
    {
        std::unordered_map<std::string, float> weights;
        for (size_t i = 0; i < drivers.size(); ++i)
            if (drivers[i].kind == DriverTarget::Morph && m_bindings[i].amount != 0.f)
                weights[drivers[i].target] += m_bindings[i].amount;
        for (auto* object : m_morphOwners)
            for (auto* component : object->Components)
                if (auto* material = dynamic_cast<MaterialPropertyMorph*>(component)) material->SetDrivenMorphWeights(weights);
                else if (auto* warp = dynamic_cast<SpriteWarp*>(component)) warp->SetDrivenMorphWeights(weights);
                else if (auto* morphs = dynamic_cast<RigMorphControls*>(component)) morphs->SetDrivenMorphWeights(weights);
    }
    if (auto* constraints = Owner ? Owner->GetComponent<RigConstraints>() : nullptr)
    {
        // A parameter at rest leaves a clip's own switches alone.
        std::unordered_map<std::string, bool> switches, resting;
        if (m_drivesSwitches)
            for (size_t i = 0; i < drivers.size(); ++i)
                if (drivers[i].kind == DriverTarget::IkSwitch && (m_bindings[i].parameter || m_bindings[i].watched))
                    (m_bindings[i].watched || m_set.count(drivers[i].parameter) || m_animated.count(drivers[i].parameter) ? switches : resting)
                        [drivers[i].target] = m_bindings[i].amount >= .5f;
        constraints->SetDrivenIkSwitches(std::move(switches), std::move(resting));
    }
}

void ControlRig::RestoreBone(Object& bone, const BonePose& last, bool edited) const
{
    auto& transform = bone.transform;
    const glm::vec3 position(transform.position);
    if ((Same(position, last.outputPosition) && Same(transform.rotation, last.outputRotation) && Same(transform.scale, last.outputScale)) ||
        (Same(position, last.finalPosition) && Same(transform.rotation, last.finalRotation) && Same(transform.scale, last.outputScale)))
    {
        transform.position = last.inputPosition;
        transform.rotation = last.inputRotation;
        transform.scale = last.inputScale;
    }
    else if (edited)
    {
        const glm::quat input = glm::normalize(glm::quat(transform.rotation) * glm::inverse(last.offset.rotation));
        transform.position -= glm::dvec3(input * last.offset.position);
        transform.rotation = glm::eulerAngles(input);
        for (int axis = 0; axis < 3; ++axis)
            if (std::abs(last.offset.scale[axis]) > 1e-5f) transform.scale[axis] /= last.offset.scale[axis];
    }
}

void ControlRig::Apply(bool shapes)
{
    UpdateAmounts();
    RemoveCorrectives();
    for (const auto& [bone, last] : m_bones) RestoreBone(*bone, last, keepEdits && !m_sampled);
    m_bones.clear();
    RunOwnRig();
    m_sampled = false;
    OffsetBones(DriverSource::Parameter, m_bones);
    UpdateAngles();
    if (!shapes) return;
    DriveMeshes();
    FeedMorphComponents();
}

void ControlRig::OffsetBones(DriverSource source, std::unordered_map<Object*, BonePose>& poses)
{
    for (size_t i = 0; i < drivers.size(); ++i)
    {
        const float amount = m_bindings[i].amount;
        Object* bone = m_bindings[i].bone;
        if (!bone || amount == 0.f || drivers[i].source != source) continue;
        auto [found, inserted] = poses.try_emplace(bone);
        auto& pose = found->second;
        if (inserted)
        {
            pose.inputPosition = bone->transform.position;
            pose.inputRotation = bone->transform.rotation;
            pose.inputScale = bone->transform.scale;
        }
        pose.offset.Add(drivers[i], amount);
    }
    for (auto& [bone, pose] : poses)
    {
        const glm::quat input(pose.inputRotation);
        pose.outputPosition = pose.inputPosition + input * pose.offset.position;
        pose.outputRotation = glm::eulerAngles(glm::normalize(input * pose.offset.rotation));
        pose.outputScale = pose.inputScale * pose.offset.scale;
        bone->transform.position = pose.outputPosition;
        bone->transform.rotation = pose.outputRotation;
        bone->transform.scale = pose.outputScale;
        pose.finalPosition = pose.outputPosition;
        pose.finalRotation = pose.outputRotation;
    }
}

void ControlRig::DriveMeshes()
{
    for (const auto& [mesh, driven] : m_meshDrivers)
    {
        std::vector<float> weights = mesh->GetMorphWeights();
        DriveMorphs(*mesh, weights);
        mesh->SetMorphWeights(weights);
    }
    // Meshes that lost their last driver get their own weights back.
    for (auto it = m_morphs.begin(); it != m_morphs.end();)
        if (m_meshDrivers.count(it->first)) ++it;
        else
        {
            if (it->first->GetMorphWeights() == it->second.output) it->first->SetMorphWeights(it->second.input);
            it = m_morphs.erase(it);
        }
}

void ControlRig::RemoveCorrectives()
{
    if (m_correctives.empty()) return;
    Bind();
    for (const auto& [bone, last] : m_correctives) RestoreBone(*bone, last, keepEdits && !m_sampled);
    m_correctives.clear();
}

void ControlRig::RefreshPoseOutputs()
{
    RemoveCorrectives(); // physics may refresh the outputs a second time
    for (auto& [bone, pose] : m_bones)
    {
        pose.finalPosition = bone->transform.position;
        pose.finalRotation = bone->transform.rotation;
    }
    if (m_ownRig) m_ownRig->RefreshFinal();
    if (!m_watchesBones) return;
    // Material and bone morphs were applied with the angles from before the constraints.
    if (UpdateAngles()) DriveMeshes();
    OffsetBones(DriverSource::BoneAngle, m_correctives);
}

void ControlRig::RemoveOffsets()
{
    Bind();
    for (const auto* poses : { &m_correctives, &m_bones })
        for (const auto& [bone, last] : *poses) RestoreBone(*bone, last, true);
    if (m_ownRig) m_ownRig->Restore(true);
    for (auto& [mesh, last] : m_morphs)
        if (mesh->GetMorphWeights() == last.output) mesh->SetMorphWeights(last.input);
    m_bones.clear();
    m_correctives.clear();
    m_morphs.clear();
    for (auto* object : m_morphOwners)
        if (auto* warp = object->GetComponent<SpriteWarp>()) warp->SetDrivenMorphWeights({});
}

void ControlRig::SetOffset(Driver& driver, const BoneTransform& from, const BoneTransform& to)
{
    const glm::quat rest(from.rotation);
    driver.position = glm::inverse(rest) * (to.position - from.position);
    driver.rotation = glm::degrees(glm::eulerAngles(glm::normalize(glm::inverse(rest) * glm::quat(to.rotation))));
    for (int axis = 0; axis < 3; ++axis)
        driver.scale[axis] = std::abs(from.scale[axis]) > 1e-5f ? to.scale[axis] / from.scale[axis] : 1.f;
}

// ---- Places --------------------------------------------------------------------
Object* ControlRig::FindBone(const std::string& name) const
{
    if (name.empty() || !Owner) return nullptr;
    if (const auto* model = ResolveModel())
        for (auto* node : model->ResolveNodes())
            if (node && node->name == name) return node;
    return Owner->FindObjectInChildrenByName(name);
}

void ControlRig::Attach(Anchor& anchor, const std::string& name) const
{
    anchor.bone = name;
    if (const auto* bone = FindBone(name))
        anchor.boneRest = glm::normalize(glm::inverse(MatrixRotation(Owner->transform.GetWorldMatrix())) *
            MatrixRotation(bone->transform.GetWorldMatrix()));
}

glm::mat4 ControlRig::AnchorMatrix(const Anchor& anchor, const glm::mat3* camera) const
{
    const glm::mat4 model = Owner ? Owner->transform.GetWorldMatrix() : glm::mat4(1.f);
    const glm::quat modelRotation = MatrixRotation(model);
    const float scale = MatrixScale(model);
    glm::vec3 position(model[3]);
    glm::quat turned = Unturned;
    if (const auto* bone = FindBone(anchor.bone))
    {
        const glm::mat4 world = bone->transform.GetWorldMatrix();
        position = glm::vec3(world[3]);
        if (anchor.followRotation)
            turned = glm::normalize(glm::inverse(modelRotation) * MatrixRotation(world) * glm::inverse(anchor.boneRest));
    }
    position += modelRotation * (turned * anchor.offset) * scale;
    const glm::mat3 basis = camera ? *camera : glm::mat3_cast(modelRotation * turned * glm::quat(glm::radians(anchor.rotation)));
    glm::mat4 result(basis * scale);
    result[3] = glm::vec4(position, 1.f);
    return result;
}

glm::mat4 ControlRig::PanelMatrix(const Panel& panel, const glm::mat3* camera) const
{
    return glm::scale(AnchorMatrix(panel.anchor, panel.faceCamera ? camera : nullptr), glm::vec3(panel.size));
}

glm::mat4 ControlRig::ControlMatrix(const Control& control, const glm::mat3* camera) const
{
    if (const auto* panel = FindPanel(control.panel); panel && panel->floating)
        return PanelMatrix(*panel, camera) * glm::translate(glm::mat4(1.f), control.anchor.offset) *
            glm::mat4_cast(glm::quat(glm::radians(control.anchor.rotation)));
    return AnchorMatrix(control.anchor, nullptr);
}

glm::vec2 ControlRig::HandlePlace(const Control& control) const
{
    glm::vec2 place(0.f);
    if (control.kind != ControlKind::Slider) return place;
    if (const auto* x = FindParameter(control.xParameter)) place.x = ToHandle(*x, ValueOf(*x)) * (control.invertX ? -1.f : 1.f);
    if (const auto* y = FindParameter(control.yParameter)) place.y = ToHandle(*y, ValueOf(*y)) * (control.invertY ? -1.f : 1.f);
    return place * glm::vec2(control.travel);
}

bool ControlRig::IsShown(const Control& control) const
{
    const auto* panel = FindPanel(control.panel);
    return !panel || panel->visible;
}

// ---- What the model has ----------------------------------------------------------
std::vector<std::string> ControlRig::MorphNames() const
{
    std::vector<std::string> names;
    std::unordered_set<std::string> known;
    const auto add = [&](const std::string& name) { if (!name.empty() && known.insert(name).second) names.push_back(name); };
    EachObject(Owner, [&](Object& object)
    {
        if (const auto* mesh = object.GetComponent<Mesh>()) for (const auto& target : mesh->GetMorphTargets()) add(target.name);
        if (const auto* material = object.GetComponent<MaterialPropertyMorph>()) for (const auto& morph : material->morphs) add(morph.name);
        if (const auto* warp = object.GetComponent<SpriteWarp>()) for (const auto& shape : warp->shapes) add(shape.name);
        if (const auto* morphs = object.GetComponent<RigMorphControls>())
        {
            for (const auto& morph : morphs->boneMorphs) add(morph.name);
            for (const auto& morph : morphs->impulseMorphs) add(morph.name);
        }
    });
    return names;
}

std::vector<std::string> ControlRig::BoneNames() const
{
    std::vector<std::string> names;
    if (const auto* model = ResolveModel())
        for (const auto* node : model->ResolveNodes()) if (node) names.push_back(node->name);
    return names;
}

std::vector<std::string> ControlRig::Problems() const
{
    std::vector<std::string> problems;
    const auto morphs = MorphNames();
    const std::unordered_set<std::string> morphSet(morphs.begin(), morphs.end());
    std::unordered_set<std::string> names;
    if (const auto* own = OwnRig())
    {
        problems = m_ownRigMissing;
        const auto& file = own->Rig();
        for (const auto& parameter : parameters)
            if (!parameter.rigProperty.empty() && file.FindProperty(file.FindBone(parameter.rigBone), parameter.rigProperty) < 0)
                problems.push_back("Parameter '" + parameter.name + "' sets a property the rig does not have: '" + parameter.rigProperty + "' of '" + parameter.rigBone + "'.");
    }
    else if (!m_ownRigProblem.empty()) problems.push_back(m_ownRigProblem);
    for (const auto& parameter : parameters)
        if (parameter.name.empty()) problems.push_back("A parameter has no name.");
        else if (!names.insert(parameter.name).second) problems.push_back("Two parameters are named '" + parameter.name + "'; only the first works.");
        else if (parameter.maximum <= parameter.minimum) problems.push_back("Parameter '" + parameter.name + "' has no range.");
    const auto parameter = [&](const std::string& who, const std::string& name)
    { if (!name.empty() && !names.count(name)) problems.push_back(who + " uses a parameter that does not exist: '" + name + "'."); };
    const auto bone = [&](const std::string& who, const std::string& name)
    { if (!name.empty() && !FindBone(name)) problems.push_back(who + " uses a bone the model does not have: '" + name + "'."); };
    for (const auto& panel : panels) if (panel.floating) bone("Panel '" + panel.name + "'", panel.anchor.bone);
    for (const auto& control : controls)
    {
        const std::string who = "Control '" + control.name + "'";
        if (!control.panel.empty() && !FindPanel(control.panel)) problems.push_back(who + " is in a panel that does not exist: '" + control.panel + "'.");
        bone(who, control.anchor.bone);
        parameter(who, control.xParameter);
        parameter(who, control.yParameter);
        if (control.kind == ControlKind::Bone ? control.anchor.bone.empty() : control.xParameter.empty() && control.yParameter.empty())
            problems.push_back(who + " controls nothing.");
    }
    for (const auto& driver : drivers)
    {
        const std::string who = "The driver of '" + driver.target + "'";
        if (driver.source == DriverSource::BoneAngle)
        {
            if (driver.sourceBone.empty()) problems.push_back(who + " watches no bone.");
            bone(who, driver.sourceBone);
            if (driver.kind == DriverTarget::Bone && driver.sourceBone == driver.target) problems.push_back(who + " moves the bone it watches.");
        }
        else if (driver.parameter.empty()) problems.push_back(who + " has no parameter.");
        parameter(who, driver.parameter);
        parameter(who, driver.gate);
        const std::string& by = driver.source == DriverSource::BoneAngle ? driver.sourceBone : driver.parameter;
        if (driver.target.empty()) problems.push_back("A driver of '" + by + "' has no target.");
        else if (driver.kind == DriverTarget::Morph && !morphSet.count(driver.target)) problems.push_back("The model has no morph '" + driver.target + "' (driven by '" + by + "').");
        else if (driver.kind != DriverTarget::Morph) bone(who, driver.target);
    }
    for (const auto& expression : expressions)
        for (const auto& [name, value] : expression.values) parameter("Expression '" + expression.name + "'", name);
    return problems;
}

void ControlRig::RemoveParameter(const std::string& name)
{
    parameters.erase(std::remove_if(parameters.begin(), parameters.end(), [&](const auto& item) { return item.name == name; }), parameters.end());
    drivers.erase(std::remove_if(drivers.begin(), drivers.end(), [&](const auto& item)
        { return (item.source == DriverSource::Parameter && item.parameter == name) || item.gate == name; }), drivers.end());
    for (auto& expression : expressions)
        expression.values.erase(std::remove_if(expression.values.begin(), expression.values.end(), [&](const auto& item) { return item.first == name; }), expression.values.end());
    controls.erase(std::remove_if(controls.begin(), controls.end(), [&](auto& item)
    {
        const bool used = item.xParameter == name || item.yParameter == name;
        if (item.xParameter == name) item.xParameter.clear();
        if (item.yParameter == name) item.yParameter.clear();
        return used && item.kind != ControlKind::Bone && item.xParameter.empty() && item.yParameter.empty();
    }), controls.end());
    for (auto& parameter : parameters) if (parameter.mirror == name) parameter.mirror.clear();
    m_set.erase(name);
    MarkConfigurationDirty();
}

bool ControlRig::RenameParameter(const std::string& name, const std::string& renamed)
{
    auto* parameter = FindParameter(name);
    if (!parameter || renamed.empty() || FindParameter(renamed)) return false;
    parameter->name = renamed;
    const auto change = [&](std::string& used) { if (used == name) used = renamed; };
    for (auto& item : parameters) change(item.mirror);
    for (auto& item : drivers) { change(item.parameter); change(item.gate); }
    for (auto& item : controls) { change(item.xParameter); change(item.yParameter); }
    for (auto& item : expressions) for (auto& value : item.values) change(value.first);
    m_set.erase(name);
    MarkConfigurationDirty();
    return true;
}

// ---- Saving --------------------------------------------------------------------------
JsonValue ControlRig::Serialize() const
{
    JsonValue value = Component::Serialize();
    value.Set("influence", JsonValue(influence));
    value.Set("clampMorphs", JsonValue(clampMorphs));
    value.Set("controlScale", JsonValue(controlScale));
    value.Set("showNames", JsonValue(showNames));
    if (!rigFile.empty())
        value.Set("rigFile", JsonValue(rigFile)).Set("rigUse", JsonValue(RigUses[static_cast<size_t>(rigUse)]))
            .Set("rigPosition", Vector(rigPosition)).Set("rigRotation", Vector(rigRotation)).Set("rigScale", JsonValue(rigScale));
    JsonValue list = JsonValue::MakeArray();
    for (const auto& item : parameters)
    {
        JsonValue entry = JsonValue::MakeObject();
        entry.Set("name", JsonValue(item.name)).Set("panel", JsonValue(item.panel))
            .Set("kind", JsonValue(ParameterKinds[static_cast<size_t>(item.kind)]))
            .Set("minimum", JsonValue(item.minimum)).Set("maximum", JsonValue(item.maximum)).Set("value", JsonValue(item.value));
        if (!item.mirror.empty()) entry.Set("mirror", JsonValue(item.mirror));
        if (item.mirrorFlips) entry.Set("mirrorFlips", JsonValue(true));
        if (!item.choices.empty())
        {
            JsonValue choices = JsonValue::MakeArray();
            for (const auto& choice : item.choices) choices.Push(JsonValue(choice));
            entry.Set("choices", std::move(choices));
        }
        if (!item.rigProperty.empty()) entry.Set("rigBone", JsonValue(item.rigBone)).Set("rigProperty", JsonValue(item.rigProperty));
        list.Push(std::move(entry));
    }
    value.Set("parameters", std::move(list));
    list = JsonValue::MakeArray();
    for (const auto& item : panels)
    {
        JsonValue entry = JsonValue::MakeObject();
        entry.Set("name", JsonValue(item.name)).Set("visible", JsonValue(item.visible)).Set("floating", JsonValue(item.floating));
        Write(entry, item.anchor);
        entry.Set("size", JsonValue(item.size)).Set("extent", Vector(item.extent)).Set("faceCamera", JsonValue(item.faceCamera))
            .Set("frame", JsonValue(item.frame)).Set("color", Vector(item.color));
        list.Push(std::move(entry));
    }
    value.Set("panels", std::move(list));
    list = JsonValue::MakeArray();
    for (const auto& item : controls)
    {
        JsonValue entry = JsonValue::MakeObject();
        entry.Set("name", JsonValue(item.name)).Set("panel", JsonValue(item.panel))
            .Set("kind", JsonValue(ControlKinds[static_cast<size_t>(item.kind)])).Set("shape", JsonValue(ControlShapeName(item.shape)));
        Write(entry, item.anchor);
        entry.Set("size", JsonValue(item.size)).Set("travel", Vector(item.travel)).Set("xParameter", JsonValue(item.xParameter))
            .Set("yParameter", JsonValue(item.yParameter)).Set("invertX", JsonValue(item.invertX)).Set("invertY", JsonValue(item.invertY))
            .Set("color", Vector(item.color));
        if (!item.points.empty())
        {
            JsonValue points = JsonValue::MakeArray();
            for (const auto& point : item.points) for (int axis = 0; axis < 3; ++axis) points.Push(JsonValue(point[axis]));
            entry.Set("points", std::move(points));
        }
        list.Push(std::move(entry));
    }
    value.Set("controls", std::move(list));
    list = JsonValue::MakeArray();
    for (const auto& item : drivers)
    {
        JsonValue entry = JsonValue::MakeObject(), keys = JsonValue::MakeArray();
        for (const auto& key : item.keys) keys.Push(JsonValue(key.x)).Push(JsonValue(key.y));
        entry.Set("parameter", JsonValue(item.parameter)).Set("target", JsonValue(item.target))
            .Set("kind", JsonValue(DriverTargets[static_cast<size_t>(item.kind)])).Set("keys", std::move(keys));
        if (!item.gate.empty()) entry.Set("gate", JsonValue(item.gate));
        if (item.source == DriverSource::BoneAngle)
            entry.Set("source", JsonValue(DriverSources[static_cast<size_t>(item.source)])).Set("sourceBone", JsonValue(item.sourceBone))
                .Set("sourceAxis", JsonValue(AngleAxes[static_cast<size_t>(item.sourceAxis)]))
                .Set("sourceRest", Floats({ item.sourceRest.x, item.sourceRest.y, item.sourceRest.z, item.sourceRest.w }));
        if (item.kind == DriverTarget::Bone)
            entry.Set("position", Vector(item.position)).Set("rotation", Vector(item.rotation)).Set("scale", Vector(item.scale));
        list.Push(std::move(entry));
    }
    value.Set("drivers", std::move(list));
    if (!expressions.empty())
    {
        list = JsonValue::MakeArray();
        for (const auto& item : expressions)
        {
            JsonValue entry = JsonValue::MakeObject(), names = JsonValue::MakeArray(), values = JsonValue::MakeArray();
            for (const auto& [name, amount] : item.values) { names.Push(JsonValue(name)); values.Push(JsonValue(amount)); }
            entry.Set("name", JsonValue(item.name)).Set("parameters", std::move(names)).Set("values", std::move(values));
            list.Push(std::move(entry));
        }
        value.Set("expressions", std::move(list));
    }
    return value;
}

void ControlRig::Deserialize(const JsonValue& value)
{
    influence = Number(value["influence"], 1.f);
    clampMorphs = Flag(value["clampMorphs"], true);
    controlScale = Number(value["controlScale"], 1.f);
    showNames = Flag(value["showNames"], false);
    rigFile = Text(value["rigFile"]);
    rigUse = Named<RigUse>(RigUses, Text(value["rigUse"]));
    rigPosition = Vector(value["rigPosition"], glm::vec3(0.f));
    rigRotation = Vector(value["rigRotation"], glm::vec3(0.f));
    rigScale = Number(value["rigScale"], 1.f);
    parameters.clear(); panels.clear(); controls.clear(); drivers.clear(); expressions.clear();
    const auto each = [&](const char* name, const auto& read)
    { for (size_t i = 0; i < value[name].ArraySize(); ++i) read(value[name].ArrayAt(i)); };
    each("parameters", [&](const JsonValue& entry)
    {
        auto& item = parameters.emplace_back();
        item.name = Text(entry["name"]);
        item.panel = Text(entry["panel"]);
        item.kind = Named<ParameterKind>(ParameterKinds, entry["kind"].AsString());
        item.minimum = Number(entry["minimum"], 0.f);
        item.maximum = Number(entry["maximum"], 1.f);
        item.value = Number(entry["value"], 0.f);
        item.mirror = Text(entry["mirror"]);
        item.mirrorFlips = Flag(entry["mirrorFlips"], false);
        item.rigBone = Text(entry["rigBone"]);
        item.rigProperty = Text(entry["rigProperty"]);
        for (size_t i = 0; i < entry["choices"].ArraySize(); ++i) item.choices.push_back(Text(entry["choices"].ArrayAt(i)));
    });
    each("panels", [&](const JsonValue& entry)
    {
        auto& item = panels.emplace_back();
        item.name = Text(entry["name"]);
        item.visible = Flag(entry["visible"], true);
        item.floating = Flag(entry["floating"], false);
        Read(entry, item.anchor);
        item.size = Number(entry["size"], 1.f);
        item.extent = Vector(entry["extent"], item.extent);
        item.faceCamera = Flag(entry["faceCamera"], false);
        item.frame = Flag(entry["frame"], true);
        item.color = Vector(entry["color"], item.color);
    });
    each("controls", [&](const JsonValue& entry)
    {
        auto& item = controls.emplace_back();
        item.name = Text(entry["name"]);
        item.panel = Text(entry["panel"]);
        item.kind = Named<ControlKind>(ControlKinds, entry["kind"].AsString());
        item.shape = ControlShapeFromName(entry["shape"].AsString());
        Read(entry, item.anchor);
        item.size = Number(entry["size"], .1f);
        item.travel = Vector(entry["travel"], item.travel);
        item.xParameter = Text(entry["xParameter"]);
        item.yParameter = Text(entry["yParameter"]);
        item.invertX = Flag(entry["invertX"], false);
        item.invertY = Flag(entry["invertY"], false);
        item.color = Vector(entry["color"], item.color);
        const auto& points = entry["points"];
        for (size_t i = 0; i + 2 < points.ArraySize(); i += 3)
            item.points.emplace_back(points.ArrayAt(i).AsFloat(), points.ArrayAt(i + 1).AsFloat(), points.ArrayAt(i + 2).AsFloat());
    });
    each("drivers", [&](const JsonValue& entry)
    {
        auto& item = drivers.emplace_back();
        item.parameter = Text(entry["parameter"]);
        item.gate = Text(entry["gate"]);
        item.source = Named<DriverSource>(DriverSources, Text(entry["source"]));
        item.sourceBone = Text(entry["sourceBone"]);
        if (entry["sourceAxis"].IsString()) item.sourceAxis = Named<AngleAxis>(AngleAxes, entry["sourceAxis"].AsString());
        Read(entry["sourceRest"], item.sourceRest);
        item.target = Text(entry["target"]);
        item.kind = Named<DriverTarget>(DriverTargets, entry["kind"].AsString());
        if (const auto& keys = entry["keys"]; keys.ArraySize() >= 2)
        {
            item.keys.clear();
            for (size_t i = 0; i + 1 < keys.ArraySize(); i += 2) item.keys.emplace_back(keys.ArrayAt(i).AsFloat(), keys.ArrayAt(i + 1).AsFloat());
            std::stable_sort(item.keys.begin(), item.keys.end(), [](const auto& a, const auto& b) { return a.x < b.x; });
        }
        item.position = Vector(entry["position"], item.position);
        item.rotation = Vector(entry["rotation"], item.rotation);
        item.scale = Vector(entry["scale"], item.scale);
    });
    each("expressions", [&](const JsonValue& entry)
    {
        auto& item = expressions.emplace_back();
        item.name = Text(entry["name"]);
        for (size_t i = 0; i < std::min(entry["parameters"].ArraySize(), entry["values"].ArraySize()); ++i)
            item.values.emplace_back(Text(entry["parameters"].ArrayAt(i)), Number(entry["values"].ArrayAt(i), 0.f));
    });
    Component::Deserialize(value);
}

std::vector<ControlRig::Action> ControlRig::GetActions()
{
    std::vector<Action> actions;
    const auto add = [&](const char* name, const char* help, auto&& build, bool needsModel = true)
    {
        Action action;
        action.name = name;
        action.help = help;
        action.run = [this, build]
        {
            ActionResult result;
            const auto built = build(*this);
            result.changed = built.added != 0;
            result.failed = !built.found;
            result.message = built.message;
            return result;
        };
        if (needsModel && !ResolveModel()) action.unavailable = "The object needs a Model component.";
        actions.push_back(std::move(action));
    };
    add("Build Face Controls", "Makes a face board, parameters and drivers from the model's morphs and eye and jaw bones. Keeps what is there.",
        [](ControlRig& rig) { return ControlRigBuilder::BuildFace(rig); });
    add("Build Hand Controls", "Makes a board for each hand with sliders that curl and spread its fingers. Keeps what is there.",
        [](ControlRig& rig) { return ControlRigBuilder::BuildHands(rig); });
    add("Build Body Controls", "Puts a shape on each main bone (head, chest, hands...). Keeps what is there.",
        [](ControlRig& rig) { return ControlRigBuilder::BuildBody(rig); });
    add("Build From Rig File", "Uses the character's own rig, as it is in Blender: its controls, constraints and properties, from the .controlrig file "
        "that tools/blender/export_control_rig.py writes. Without a rig file set: the one in the model's folder. Keeps what is there.",
        [](ControlRig& rig)
        {
            const std::string file = rig.FindRigFile();
            if (file.empty()) return ControlRigBuilder::Result{ false, 0, "Set the rig file first: the model's folder has none, or more than one." };
            return ControlRigBuilder::BuildFromFile(rig, file);
        });
    const auto turn = [](const ControlRig& rig) { return SpriteRigBuilder::Settings{ rig.turnDegrees, rig.turnRoundness, {} }; };
    add("Group Head", "For a layered character, before it is rigged: puts the parts of its head below an object named Head, so a control can tilt it. "
        "Nothing moves, and the order stays.",
        [turn](ControlRig& rig) { return SpriteRigBuilder::GroupHead(rig, turn(rig)); }, false);
    add("Build Layered Character", "Rigs a character made of Sprites below this object, named by what they show (Face, Eye L, Hair Front): "
        "bones, Sprite Warps and a board that turns the head. Keeps what is there.",
        [turn](ControlRig& rig) { return SpriteRigBuilder::Build(rig, turn(rig)); }, false);
    add("Rebuild Head Turn", "Makes the turning head's shapes of a layered character again, after a part moved or its Turn Depth changed.",
        [turn](ControlRig& rig) { return SpriteRigBuilder::RebuildTurn(rig, turn(rig)); }, false);
    return actions;
}
}
