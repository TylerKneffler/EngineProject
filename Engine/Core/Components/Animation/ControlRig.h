#pragma once
#include "Core/Component.h"
#include "Core/Components/Animation/ControlShape.h"
#include "Core/Model/Animation/AnimationClip.h"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Engine::Components
{
class Model;
class Mesh;
class ControlRigBones;
// An animator's controls for a model, on the object with its Model component.
// Parameters are named numbers ("Smile L", "Look X"). Drivers turn them into
// morph weights and bone offsets. Controls are shapes in the Animation Editor's
// view that move parameters or pick a bone; panels group both, and a floating
// panel is a board beside the character. Clips key parameters
// (AnimationClip::rigParameters); game code sets them with SetValue.
class ControlRig final : public Engine::Core::Component
{
public:
    // Where something sits: a bone, moved and turned along the model's axes.
    struct Anchor
    {
        std::string bone;               // empty: the model itself
        glm::vec3 offset { 0.f };       // model units
        glm::vec3 rotation { 0.f };     // degrees
        bool followRotation = false;    // turn with the bone, not only move with it
        glm::quat boneRest { 1.f, 0.f, 0.f, 0.f }; // the bone's rotation in the model when it was attached
    };
    enum class ParameterKind { Slider, Toggle, Choice };
    struct Parameter
    {
        std::string name;
        std::string panel;
        ParameterKind kind = ParameterKind::Slider;
        float minimum = 0.f, maximum = 1.f;
        float value = 0.f;              // while nothing animates or sets it
        std::string mirror;             // the same control of the other side
        bool mirrorFlips = false;       // mirrored, a value turns around the middle: gaze, a mouth to one side
        std::vector<std::string> choices; // Choice: 0 is the first
        // Sets this property of the character's own rig, such as IK_FK of a hand.
        std::string rigBone, rigProperty;
    };
    struct Panel
    {
        std::string name;
        bool visible = true;
        bool floating = false;          // a board; otherwise only a group
        Anchor anchor;
        float size = 1.f;               // model units of one panel unit
        glm::vec3 extent { 1.f, 1.f, 0.f }; // half its width and height, in panel units
        bool faceCamera = false;
        bool frame = true;
        glm::vec3 color { .55f, .6f, .7f };
    };
    enum class ControlKind { Slider, Toggle, Bone };
    struct Control
    {
        std::string name;
        std::string panel;
        ControlKind kind = ControlKind::Slider;
        ControlShape shape = ControlShape::Circle;
        std::vector<glm::vec3> points;  // Custom: one line, in -1..1
        // On a floating panel only the offset counts, in panel units.
        Anchor anchor;
        float size = .1f;               // half the shape
        glm::vec3 travel { .25f, .25f, 0.f }; // how far the handle goes from the middle
        std::string xParameter, yParameter; // one is a slider, both a 2D pad
        bool invertX = false, invertY = false;
        glm::vec3 color { .3f, .85f, .95f };
    };
    // Named values of some parameters, such as a smile. Others keep theirs.
    struct Expression
    {
        std::string name;
        std::vector<std::pair<std::string, float>> values;
    };
    enum class DriverTarget { Morph, Bone, IkSwitch };
    // A parameter, or how far a bone has turned: a shape that repairs a bent elbow.
    enum class DriverSource { Parameter, BoneAngle };
    enum class AngleAxis { X, Y, Z, Bend }; // the turn about one of the bone's axes, or all of it
    struct Driver
    {
        DriverSource source = DriverSource::Parameter;
        std::string sourceBone;
        AngleAxis sourceAxis = AngleAxis::Bend;
        glm::quat sourceRest { 1.f, 0.f, 0.f, 0.f }; // the bone's own rotation at an angle of 0
        std::string parameter;
        std::string gate;               // optional second parameter that scales this one by its value over its maximum (combination shapes)
        DriverTarget kind = DriverTarget::Morph;
        std::string target;             // morph, bone, or IK controller bone
        std::vector<glm::vec2> keys { { 0.f, 0.f }, { 1.f, 1.f } }; // parameter value or degrees, amount; straight between them
        // Bone: what an amount of 1 adds to its animated pose, along its own axes.
        glm::vec3 position { 0.f }, rotation { 0.f }, scale { 1.f };
    };

    ControlRig();
    ~ControlRig() override;
    std::vector<Parameter> parameters;
    std::vector<Panel> panels;
    std::vector<Control> controls;
    std::vector<Driver> drivers;
    std::vector<Expression> expressions;
    float influence = 1.f;      // of all drivers
    bool clampMorphs = true;    // keep driven morph weights in 0..1
    float controlScale = 1.f;   // of the shapes in the view
    bool showNames = false;

    // ---- The character's own rig, from the program it was made in: a .controlrig file. ----
    enum class RigUse
    {
        ControlClips,   // while a clip that moves the controls plays, or none does; other clips move the bones themselves
        Always, Never
    };
    std::string rigFile;
    RigUse rigUse = RigUse::ControlClips;
    // How Blender's space lies in the object above the first bone. Found when the rig is built.
    glm::vec3 rigPosition { 0.f }, rigRotation { 0.f }; // degrees
    float rigScale = 1.f;
    // Loaded and bound, or null: no file, or it cannot be read (Problems says why).
    ControlRigBones* OwnRig();
    const ControlRigBones* OwnRig() const { return const_cast<ControlRig*>(this)->OwnRig(); }
    float RigWeight() const { return m_rigWeight; }
    // Whether a clip has keys on the own rig's bones, all of them on controls.
    bool KeysOnlyControls(const Engine::Model::AnimationClip& clip) const;
    // The file to build from: rigFile, or the only .controlrig in the model's folder.
    std::string FindRigFile() const;

    // ---- Values. A set value beats an animated one, which beats the parameter's own. ----
    const Parameter* FindParameter(const std::string& name) const;
    Parameter* FindParameter(const std::string& name);
    Panel* FindPanel(const std::string& name);
    const Panel* FindPanel(const std::string& name) const;
    float GetValue(const std::string& name) const;
    bool SetValue(const std::string& name, float value); // false: no such parameter
    void ClearValue(const std::string& name) { m_set.erase(name); }
    void ClearValues() { m_set.clear(); m_amounts.clear(); }
    bool IsSet(const std::string& name) const { return m_set.count(name) != 0; }
    const std::unordered_map<std::string, float>& SetValues() const { return m_set; }
    // The same pose on the other side: the parameter and value that mirror these.
    std::pair<std::string, float> Mirrored(const std::string& name, float value) const;

    // ---- Expressions. Amounts blend: each adds its distance from rest. ----
    Expression* FindExpression(const std::string& name);
    const Expression* FindExpression(const std::string& name) const;
    // What these amounts make of every parameter that has a part in them.
    std::vector<std::pair<std::string, float>> Blend(const std::vector<std::pair<std::string, float>>& amounts) const;
    // Sets the values of all expressions together; one at 0 lets go of its parameters. False: no such expression.
    bool SetExpression(const std::string& name, float amount);
    float GetExpression(const std::string& name) const;
    // Keeps the values that are not at rest under a name, new or not. False: all of them are.
    bool SaveExpression(const std::string& name);

    // From AnimationManager, after it has written the bones and before the morphs.
    // Rig weight: how much of the pose comes from clips that move the rig's controls.
    void SetAnimatedValues(std::unordered_map<std::string, float> values, float rigWeight = 1.f);
    // Adds the drivers' amounts to weights that are about to go to a mesh, so they are uploaded once.
    void DriveMorphs(Mesh& mesh, std::vector<float>& weights);
    // A value as a handle's place, -1 to 1, and back. 0 is the middle when the range has both signs.
    static float ToHandle(const Parameter& parameter, float value);
    static float FromHandle(const Parameter& parameter, float place);
    static float Evaluate(const Driver& driver, float value);
    // What a driver gives at a value of its parameter (or an angle) and of its gate.
    float Amount(const Driver& driver, float value, const Parameter* gate, float gateValue) const;
    // A clip's track: a toggle or choice switches at its key.
    static float Sample(const Parameter& parameter, const Engine::Model::AnimationClip::ComponentMorphTrack& track, float time);
    // What Bone drivers add to a pose, together.
    struct Offset
    {
        glm::vec3 position { 0.f }, scale { 1.f };
        glm::quat rotation { 1.f, 0.f, 0.f, 0.f };
        void Add(const Driver& driver, float amount);
    };
    // Degrees from rest, -180 to 180.
    static float Angle(const glm::quat& rotation, const glm::quat& rest, AngleAxis axis);
    // Watches a bone, with its bind pose (else its pose now) as the angle of 0.
    void Watch(Driver& driver, const std::string& bone) const;
    float SourceAngle(const Driver& driver) const;

    // ---- Pose: Scene::ApplyPoseConstraints, on the scene's thread. ----
    // Without shapes only the bones are posed: enough to know where controls are.
    void Apply(bool shapes = true);
    // After every constraint: remembers what the driven bones look like, and lets
    // the drivers that watch bones follow what the constraints did to them.
    void RefreshPoseOutputs();
    // Takes off what the drivers that watch bones added after the constraints, so that
    // those find the bones as they left them.
    void RemoveCorrectives();
    // How 'Build Layered Character' and 'Rebuild Head Turn' turn a drawn head: as far as this, on a ball (1) or a card (0).
    float turnDegrees = 30.f, turnRoundness = .6f;
    // Takes the drivers' offsets off the bones and morphs, for keying or capturing the pose below them.
    void RemoveOffsets();
    bool HasOffsets() const;
    // For the editor's pose scene, not saved: a bone somebody moved keeps its offset
    // instead of getting it a second time.
    bool keepEdits = false;

    // ---- Places in the world, scaled: the shape's plane is XY. ----
    glm::mat4 PanelMatrix(const Panel& panel, const glm::mat3* camera = nullptr) const;
    glm::mat4 ControlMatrix(const Control& control, const glm::mat3* camera = nullptr) const;
    // The handle in the control's plane.
    glm::vec2 HandlePlace(const Control& control) const;
    bool IsShown(const Control& control) const;
    // The own rig's controls: one is shown while a panel of its collections is, unless the rig hides it.
    bool IsOwnControlShown(int bone) const;
    glm::mat4 OwnControlMatrix(int bone) const; // of its shape
    // Attaches it to a bone as the model is posed now.
    void Attach(Anchor& anchor, const std::string& bone) const;

    // Names that exist on the model.
    std::vector<std::string> MorphNames() const;
    std::vector<std::string> BoneNames() const;
    Object* FindBone(const std::string& name) const;
    // Drivers, controls and panels that point at nothing.
    std::vector<std::string> Problems() const;
    // Removes a parameter with its drivers and the controls that move nothing else.
    void RemoveParameter(const std::string& name);
    // Renames it everywhere it is used here; clips keep their old track names. False: the name is taken.
    bool RenameParameter(const std::string& name, const std::string& renamed);
    // The Bone driver offset between two poses of the bone: Transform's position, Euler radians and scale.
    struct BoneTransform { glm::vec3 position { 0.f }, rotation { 0.f }, scale { 1.f }; };
    static void SetOffset(Driver& driver, const BoneTransform& from, const BoneTransform& to);

    void Start() override;
    bool RequiresUpdate() const override { return false; }
    JsonValue Serialize() const override;
    void Deserialize(const JsonValue& value) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
    std::vector<Action> GetActions() override;

private:
    struct Binding
    {
        const Parameter* parameter = nullptr;
        const Parameter* gate = nullptr;
        Object* bone = nullptr;
        Object* watched = nullptr;
        float amount = 0.f;
    };
    struct BonePose
    {
        glm::vec3 inputPosition { 0.f }, inputRotation { 0.f }, inputScale { 1.f };
        // Right after the offsets, and after every constraint.
        glm::vec3 outputPosition { 0.f }, outputRotation { 0.f }, outputScale { 1.f };
        glm::vec3 finalPosition { 0.f }, finalRotation { 0.f };
        Offset offset;                              // in it
    };
    struct MorphPose { std::vector<float> input, output; };
    Model* ResolveModel() const;
    void Bind();
    void UpdateAmounts();
    bool UpdateAngles();                // true: an amount changed
    void OffsetBones(DriverSource source, std::unordered_map<Object*, BonePose>& poses);
    void DriveMeshes();
    void AddMorphs(const Mesh& mesh, std::vector<float>& weights) const;
    void FeedMorphComponents();
    void BindOwnRig();
    void RunOwnRig();
    void RestoreBone(Object& bone, const BonePose& last, bool edited) const;
    float ValueOf(const Parameter& parameter) const;
    glm::mat4 AnchorMatrix(const Anchor& anchor, const glm::mat3* camera) const;
    std::vector<Binding> m_bindings; // one for each driver
    std::unordered_map<Mesh*, std::vector<std::pair<size_t, size_t>>> m_meshDrivers; // driver, morph
    bool m_drivesSwitches = false, m_watchesBones = false;
    std::vector<Object*> m_morphOwners; // objects with material or bone morph components
    uint64_t m_boundStructure = 0, m_boundConfiguration = 0;
    bool m_bound = false;
    bool m_sampled = false;             // an animation wrote the bones since the last Apply
    std::unordered_map<Object*, BonePose> m_bones, m_correctives;
    std::unordered_map<Mesh*, MorphPose> m_morphs;
    std::unordered_map<std::string, float> m_animated, m_set, m_amounts;
    std::unique_ptr<ControlRigBones> m_ownRig;
    std::string m_ownRigFile, m_ownRigProblem;
    std::vector<std::string> m_ownRigMissing;
    std::vector<std::pair<size_t, size_t>> m_rigProperties; // parameter, property
    glm::vec3 m_ownRigSpace[3] {};
    float m_rigWeight = 1.f;
};
}
