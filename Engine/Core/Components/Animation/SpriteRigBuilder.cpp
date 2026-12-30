#include "Core/Components/Animation/SpriteRigBuilder.h"
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/ControlRigParts.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Sprite/SpriteWarp.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <unordered_map>

namespace Engine::Components::SpriteRigBuilder
{
namespace
{
using Engine::Core::Object;
using ControlRigBuilder::Side;
using namespace ControlRigBuilder::Parts;
constexpr const char* Board = "Face";
constexpr const char* TurnShapes[] { "Turn Left", "Turn Right", "Turn Up", "Turn Down" };

struct Box
{
    glm::vec2 low { 1e9f }, high { -1e9f };
    void Add(const glm::vec2& point) { low = glm::min(low, point); high = glm::max(high, point); }
    void Add(const Box& box) { Add(box.low); Add(box.high); }
    bool Empty() const { return high.x <= low.x || high.y <= low.y; }
    glm::vec2 Middle() const { return (low + high) * .5f; }
    glm::vec2 Size() const { return high - low; }
};

struct Part
{
    Object* object = nullptr;
    Sprite* sprite = nullptr;
    std::string base;           // its name without case, spaces and side
    Side side = Side::None;
    bool head = false;
    glm::mat4 toRig { 1.f };
    glm::vec2 size { 0.f }, pivot { 0.f };
    Box box;                    // in the rig's own plane
    bool Has(std::initializer_list<const char*> words) const
    { return std::any_of(words.begin(), words.end(), [&](const char* word) { return base.find(word) != std::string::npos; }); }
    bool Hair() const { return Has({ "hair", "bang", "fringe", "ponytail", "twintail", "ahoge" }); }
    bool Brow() const { return Has({ "brow" }); }
    // With what lies on it and moves with it.
    bool Pupil() const { return Has({ "pupil", "iris", "eyeball" }) || (Has({ "eye" }) && Has({ "sparkle", "highlight", "glint", "shine" })); }
    bool Eye() const { return !Brow() && (Has({ "eye", "lash", "lid" }) || Pupil()); }
    bool Mouth() const { return Has({ "mouth", "lip" }); }
    glm::vec2 At(const glm::vec2& place) const { return glm::vec2(toRig * glm::vec4(pivot + (place - .5f) * size, 0.f, 1.f)); }
};

struct Character
{
    std::vector<Part> parts;
    Object* headGroup = nullptr;
    glm::vec2 middle { 0.f }, radius { 1.f }; // the head's ball
    size_t unloaded = 0;
};

const std::initializer_list<const char*> BodyWords { "body", "torso", "chest", "neck", "shoulder", "arm", "hand", "leg", "foot", "waist", "hip", "skirt", "shirt", "dress", "coat", "cloth", "collar" };
const std::initializer_list<const char*> HeadWords { "face", "head", "ear", "cheek", "blush", "nose", "hat", "glasses", "horn" };

Character Read(const ControlRig& rig)
{
    Character character;
    if (!rig.Owner) return character;
    const glm::mat4 toRig = glm::inverse(rig.Owner->transform.GetWorldMatrix());
    const auto tells = [](const std::string& base) // what it shows
    {
        Part part;
        part.base = base;
        return part.Hair() || part.Brow() || part.Eye() || part.Mouth() || part.Has(HeadWords) || part.Has(BodyWords);
    };
    const std::function<void(Object&, bool, bool, const ControlRigBuilder::MorphName&)> visit = [&](Object& object, bool head, bool body, const ControlRigBuilder::MorphName& group)
    {
        // A name such as "Strand 2" says nothing by itself, but its group does: "Hair".
        auto split = ControlRigBuilder::Split(object.name);
        if (&object != rig.Owner && !tells(split.base)) split.base = group.base + split.base;
        if (split.side == Side::None) split.side = group.side;
        if (&object != rig.Owner && split.base == "head" && !character.headGroup) { character.headGroup = &object; head = true; }
        if (&object != rig.Owner && std::any_of(BodyWords.begin(), BodyWords.end(), [&](const char* word) { return split.base.find(word) != std::string::npos; })) body = true;
        if (auto* sprite = object.GetComponent<Sprite>())
        {
            if (auto* scene = object.GetScene(); scene && scene->GetGraphicsProvider()) sprite->Prepare(scene->GetGraphicsProvider());
            Part part;
            part.object = &object;
            part.sprite = sprite;
            part.base = split.base;
            part.side = split.side;
            part.head = head || !body;
            part.toRig = toRig * object.transform.GetWorldMatrix();
            part.size = sprite->GetWorldSize();
            part.pivot = sprite->GetPivotOffset();
            for (const glm::vec2 corner : { glm::vec2(0.f), glm::vec2(1.f, 0.f), glm::vec2(0.f, 1.f), glm::vec2(1.f) }) part.box.Add(part.At(corner));
            if (part.box.Empty() || (sprite->drawMode == "Simple" && !sprite->GetTexture())) ++character.unloaded;
            else character.parts.push_back(std::move(part));
        }
        if (&object == rig.Owner || &object == character.headGroup) split = {};
        for (auto* child : object.Children) visit(*child, head, body, split);
    };
    visit(*rig.Owner, false, false, {});
    // The face, else the largest part of the head, is the ball that turns.
    const Part* face = nullptr;
    for (const auto& part : character.parts)
    {
        if (!part.head) continue;
        const auto rank = [](const Part& item) { return std::pair{ item.Has({ "face" }) ? 2 : item.base == "head" ? 1 : 0, item.box.Size().x * item.box.Size().y }; };
        if (!face || rank(part) > rank(*face)) face = &part;
    }
    if (face)
    {
        character.middle = face->box.Middle();
        character.radius = glm::max(face->box.Size() * .5f, glm::vec2(1e-4f));
    }
    // Whoever looks at the character sees its left on the right. Some draw it with the sides the other way round.
    for (const bool brows : { false, true })
    {
        const auto asked = [&](const Part& part) { return part.side != Side::None && (brows ? part.Brow() : part.Eye()); };
        Box left, right;
        for (const auto& part : character.parts) if (asked(part)) (part.side == Side::Left ? left : right).Add(part.box);
        if (left.Empty() || right.Empty() || left.Middle().x >= right.Middle().x) continue;
        for (auto& part : character.parts) if (asked(part)) part.side = part.side == Side::Left ? Side::Right : Side::Left;
    }
    for (auto& part : character.parts)
        if (part.side == Side::None && (part.Eye() || part.Brow()) && std::abs(part.box.Middle().x - character.middle.x) > character.radius.x * .12f)
            part.side = part.box.Middle().x > character.middle.x ? Side::Left : Side::Right;
    return character;
}

// A shape from where each point of the part goes in the rig's plane.
void Shape(const Part& part, const char* name, const std::function<glm::vec2(const glm::vec2&)>& move)
{
    auto* warp = part.object->GetComponent<SpriteWarp>();
    if (!warp) return;
    const glm::mat2 back = glm::inverse(glm::mat2(part.toRig));
    std::vector<glm::vec2> offsets(warp->PointCount());
    for (size_t i = 0; i < offsets.size(); ++i)
    {
        const glm::vec2 at = part.At(warp->PointPlace(i));
        offsets[i] = back * (move(at) - at) / glm::max(part.size, glm::vec2(1e-6f));
    }
    warp->SetShape(name, std::move(offsets));
}

void Turn(const Character& character, const Part& part, const Settings& settings)
{
    const auto* warp = part.object->GetComponent<SpriteWarp>();
    if (!warp) return;
    const float angle = glm::radians(std::clamp(settings.degrees, 1.f, 80.f)), roundness = std::clamp(settings.roundness, 0.f, 1.f);
    for (int which = 0; which < 4; ++which)
    {
        const int axis = which / 2;
        const float turn = which % 2 ? -angle : angle;
        Shape(part, TurnShapes[which], [&](const glm::vec2& at)
        {
            // How far ahead of the head's axis this point of the drawing lies.
            const glm::vec2 on = (at - character.middle) / character.radius;
            const float ahead = (std::sqrt(std::max(0.f, 1.f - glm::dot(on, on))) * roundness + warp->turnDepth) * (warp->behindHead ? -1.f : 1.f);
            glm::vec2 moved = at;
            moved[axis] = character.middle[axis] + (on[axis] * std::cos(turn) + ahead * std::sin(turn)) * character.radius[axis];
            return moved;
        });
    }
}
}

Result RebuildTurn(ControlRig& rig, const Settings& settings)
{
    Result result;
    const auto character = Read(rig);
    for (const auto& part : character.parts)
        if (const auto* warp = part.object->GetComponent<SpriteWarp>(); part.head && warp && warp->FindShape(TurnShapes[0])) { Turn(character, part, settings); ++result.added; }
    result.found = result.added != 0;
    result.message = result.found ? "Made the head turn of " + Counted(result.added, "part") + " again." : "No part has the shapes of a turning head. 'Build Layered Character' makes them.";
    return result;
}

Result Build(ControlRig& rig, const Settings& settings)
{
    Result result;
    auto character = Read(rig);
    auto& parts = character.parts;
    if (parts.empty())
    {
        result.message = character.unloaded ? "The sprites' images have not loaded, so their sizes are not known yet. Try again in a moment."
            : "There are no sprites below '" + (rig.Owner ? rig.Owner->name : std::string()) + "'. Put the character's layers there, named by what they show: Face, Eye L, Hair Front.";
        return result;
    }
    result.found = true;

    // ---- Bones: every object below the rig ----
    auto* model = rig.Owner->GetComponent<Model>();
    std::vector<Object*> nodes;
    const std::function<void(Object&)> collect = [&](Object& object) { for (auto* child : object.Children) { nodes.push_back(child); collect(*child); } };
    collect(*rig.Owner);
    std::unordered_map<std::string, size_t> named;
    size_t alike = 0;
    for (const auto* node : nodes) alike += ++named[node->name] == 2;
    if (!model)
    {
        model = rig.Owner->AddComponent<Model>();
        for (size_t i = 0; i < nodes.size(); ++i) model->BindNode(static_cast<unsigned>(i), nodes[i]);
    }
    if (!rig.Owner->GetComponent<Skeleton>())
    {
        auto* skeleton = rig.Owner->AddComponent<Skeleton>();
        const auto& bound = model->ResolveNodes();
        const glm::mat4 root = rig.Owner->transform.GetWorldMatrix();
        for (size_t i = 0; i < bound.size(); ++i)
            if (bound[i])
            {
                skeleton->jointNodes.push_back(static_cast<unsigned>(i));
                skeleton->inverseBindMatrices.push_back(glm::inverse(bound[i]->transform.GetWorldMatrix()) * root);
            }
        skeleton->showBones = false; // they would cover the drawing
        skeleton->MarkConfigurationDirty();
        ++result.added;
    }

    // ---- Warps ----
    Builder build { rig };
    const size_t parameters = rig.parameters.size(), controls = rig.controls.size();
    size_t warps = 0;
    for (const auto& part : parts)
    {
        if (part.object->GetComponent<SpriteWarp>()) continue;
        auto* warp = part.object->AddComponent<SpriteWarp>();
        const bool wide = part.box.Size().x > character.radius.x * 1.2f;
        warp->SetGrid(wide ? 6 : 4, wide ? 6 : 4);
        warp->behindHead = part.Has({ "back", "behind", "rear" }) && !part.Eye() && !part.Brow() && !part.Mouth(); // the back of the mouth is no such part
        warp->turnDepth = warp->behindHead ? .1f : part.Has({ "nose" }) ? .22f : part.Has({ "hat", "glasses", "horn" }) ? .18f : part.Hair() ? .14f :
            part.Eye() || part.Brow() || part.Mouth() ? .03f : 0.f;
        ++warps;
        ++result.added;
    }
    const auto lacks = [&](const Part& part, const char* shape) { return !part.object->GetComponent<SpriteWarp>()->FindShape(shape); };
    const auto shaped = [&](const auto& which, const char* shape, const auto& move)
    {
        bool any = false;
        for (const auto& part : parts)
            if (which(part)) { any = true; if (lacks(part, shape)) Shape(part, shape, [&](const glm::vec2& at) { return move(part, at); }); }
        return any;
    };
    const glm::vec2 middle = character.middle, radius = character.radius;

    ControlRig::Panel board;
    board.name = Board;
    board.floating = true;
    board.extent = glm::vec3(1.05f, 1.32f, 0.f);
    board.size = radius.y * .95f;
    board.anchor.bone = character.headGroup ? character.headGroup->name : std::string();
    const glm::vec2 anchor = character.headGroup
        ? glm::vec2((glm::inverse(rig.Owner->transform.GetWorldMatrix()) * character.headGroup->transform.GetWorldMatrix())[3]) : glm::vec2(0.f);
    board.anchor.offset = glm::vec3(middle + glm::vec2(radius.x * 1.5f + board.size * 1.15f, 0.f) - anchor, 0.f);
    build.Panel(board);

    // ---- The head: a pad, and its tilt ----
    const auto inHead = [](const Part& part) { return part.head; };
    if (std::any_of(parts.begin(), parts.end(), inHead))
    {
        for (const auto& part : parts) if (part.head && lacks(part, TurnShapes[0])) Turn(character, part, settings);
        for (int axis = 0; axis < 2; ++axis)
        {
            const std::string name = axis ? "Angle Y" : "Angle X";
            if (!build.Parameter(name, Board, -settings.degrees, settings.degrees)) continue;
            if (!axis) rig.FindParameter(name)->mirrorFlips = true;
            build.Shape(name, TurnShapes[axis * 2], settings.degrees);
            build.Shape(name, TurnShapes[axis * 2 + 1], -settings.degrees);
        }
        build.OnBoard("Head", ControlShape::Circle, { 0.f, .78f }, { .42f, .38f }, .09f, "Angle X", "Angle Y", MiddleColor, false, false, Board);
    }
    if (character.headGroup && build.Parameter("Angle Z", Board, -settings.degrees, settings.degrees))
    {
        rig.FindParameter("Angle Z")->mirrorFlips = true;
        build.Add("Angle Z", *character.headGroup, {}, { 0.f, 0.f, -settings.degrees }, settings.degrees); // to the right is clockwise
        build.OnBoard("Tilt", ControlShape::ArrowsX, { 0.f, .2f }, { .4f, 0.f }, .1f, "Angle Z", "", MiddleColor, false, false, Board);
    }

    // ---- Eyes and brows ----
    bool pupils = false;
    for (const auto& part : parts) pupils = pupils || part.Pupil();
    if (pupils)
    {
        const bool looksX = build.Parameter("Look X", Board, -1.f, 1.f), looksY = build.Parameter("Look Y", Board, -1.f, 1.f);
        if (looksX) rig.FindParameter("Look X")->mirrorFlips = true;
        for (const auto& part : parts)
        {
            if (!part.Pupil()) continue;
            // As far as the white around it lets it go; with all that lies on it.
            Box white, around, whole;
            for (const auto& other : parts)
                if (other.Eye() && other.side == part.side) (other.Pupil() ? whole : other.Has({ "white", "sclera" }) ? white : around).Add(other.box);
            if (white.Empty()) white = around;
            const glm::vec2 room = white.Empty() ? whole.Size() * .4f : glm::max((white.Size() - whole.Size()) * .5f, whole.Size() * .15f);
            const glm::mat2 toParent = glm::inverse(glm::mat2(glm::inverse(rig.Owner->transform.GetWorldMatrix()) * (part.object->Parent ? part.object->Parent->transform.GetWorldMatrix() : glm::mat4(1.f))));
            const glm::quat turned(part.object->transform.rotation);
            const auto local = [&](const glm::vec2& move) { return glm::inverse(turned) * glm::vec3(toParent * move, 0.f); };
            if (looksX) build.Add("Look X", *part.object, local({ room.x * .8f, 0.f }), {}, 1.f);
            if (looksY) build.Add("Look Y", *part.object, local({ 0.f, room.y * .6f }), {}, 1.f);
        }
        build.OnBoard("Look", ControlShape::Eye, { 0.f, -.16f }, { .18f, .14f }, .12f, "Look X", "Look Y", MiddleColor, false, false, Board);
    }
    for (const bool left : { true, false })
    {
        const Side side = left ? Side::Left : Side::Right;
        const std::string mark = left ? " L" : " R", other = left ? " R" : " L";
        const glm::vec3 color = left ? LeftColor : RightColor;
        const float x = left ? .72f : -.72f;
        Box eye;
        for (const auto& part : parts) if (part.Eye() && part.side == side) eye.Add(part.box);
        const std::string closed = "Blink" + mark;
        if (!eye.Empty())
        {
            const float line = eye.low.y + eye.Size().y * .3f;
            shaped([&](const Part& part) { return part.Eye() && part.side == side; }, closed.c_str(),
                [&](const Part& part, const glm::vec2& at)
                {
                    // Lashes come down but stay thick: they are the line that a closed eye is.
                    if (!part.Pupil() && part.Has({ "lash", "lid" })) return glm::vec2(at.x, line + (at.y - part.box.Middle().y) * .45f);
                    return glm::vec2(at.x, line + (at.y - line) * .06f);
                });
            if (build.Parameter(closed, Board, 0.f, 1.f, "Blink" + other)) build.Shape(closed, closed, 1.f);
            build.OnBoard(closed, ControlShape::Eye, { x, -.16f }, { 0.f, .18f }, .15f, "", closed, color, true, false, Board);
        }
        const std::string brow = "Brow" + mark;
        const auto isBrow = [&](const Part& part) { return part.Brow() && part.side == side; };
        if (std::any_of(parts.begin(), parts.end(), isBrow))
        {
            shaped(isBrow, "Raise", [&](const Part&, const glm::vec2& at) { return at + glm::vec2(0.f, radius.y * .14f); });
            shaped(isBrow, "Lower", [&](const Part& part, const glm::vec2& at)
            {
                // Down, and the end near the nose more: a frown.
                const float inner = std::clamp((left ? part.box.high.x - at.x : at.x - part.box.low.x) / std::max(part.box.Size().x, 1e-5f), 0.f, 1.f);
                return at - glm::vec2(0.f, radius.y * (.05f + .08f * inner));
            });
            // One name for both sides would move both.
            for (const auto& part : parts)
                if (isBrow(part))
                    for (const char* shape : { "Raise", "Lower" })
                        if (auto* warp = part.object->GetComponent<SpriteWarp>(); auto* own = warp->FindShape(shape)) own->name = std::string("Brow ") + shape + mark;
            if (build.Parameter(brow, Board, -1.f, 1.f, "Brow" + other))
            {
                build.Shape(brow, "Brow Raise" + mark, 1.f);
                build.Shape(brow, "Brow Lower" + mark, -1.f);
            }
            build.OnBoard(brow, ControlShape::Square, { x, .45f }, { 0.f, .16f }, .07f, "", brow, color, false, false, Board);
        }
    }

    // ---- The mouth ----
    const auto isMouth = [](const Part& part) { return part.Mouth(); };
    Box mouth;
    for (const auto& part : parts) if (part.Mouth()) mouth.Add(part.box);
    if (!mouth.Empty())
    {
        const float half = std::max(mouth.Size().x * .5f, 1e-5f), centre = mouth.Middle().x;
        const float opens = std::max(mouth.Size().y * .9f, half * .7f);
        shaped(isMouth, "Mouth Open", [&](const Part&, const glm::vec2& at) { return at - glm::vec2(0.f, opens * (mouth.high.y - at.y) / mouth.Size().y); });
        shaped(isMouth, "Mouth Wide", [&](const Part&, const glm::vec2& at) { return glm::vec2(centre + (at.x - centre) * 1.3f, at.y); });
        shaped(isMouth, "Mouth Narrow", [&](const Part&, const glm::vec2& at) { return glm::vec2(centre + (at.x - centre) * .55f, at.y); });
        const auto bend = [&](float by) { return [&, by](const Part&, const glm::vec2& at) { const float out = (at.x - centre) / half; return at + glm::vec2(0.f, by * half * (out * out - .35f)); }; };
        shaped(isMouth, "Smile", bend(.35f));
        shaped(isMouth, "Frown", bend(-.35f));
        if (build.Parameter("Jaw", Board, 0.f, 1.f)) build.Shape("Jaw", "Mouth Open", 1.f);
        if (build.Parameter("Mouth Width", Board, -1.f, 1.f)) { build.Shape("Mouth Width", "Mouth Wide", 1.f); build.Shape("Mouth Width", "Mouth Narrow", -1.f); }
        if (build.Parameter("Smile", Board, -1.f, 1.f)) { build.Shape("Smile", "Smile", 1.f); build.Shape("Smile", "Frown", -1.f); }
        build.OnBoard("Mouth", ControlShape::Mouth, { 0.f, -.62f }, { .22f, .18f }, .13f, "Mouth Width", "Jaw", MiddleColor, true, false, Board);
        build.OnBoard("Smile", ControlShape::Circle, { .72f, -.7f }, { 0.f, .16f }, .06f, "", "Smile", MiddleColor, false, false, Board);
    }

    // ---- What hangs and breathes ----
    const auto isHair = [](const Part& part) { return part.Hair(); };
    const auto swing = [&](float to) { return [&, to](const Part& part, const glm::vec2& at)
    { const float down = std::clamp((part.box.high.y - at.y) / std::max(part.box.Size().y, 1e-5f), 0.f, 1.f); return at + glm::vec2(to * radius.x * .3f * down * down, 0.f); }; };
    if (shaped(isHair, "Hair Left", swing(1.f)))
    {
        shaped(isHair, "Hair Right", swing(-1.f));
        if (build.Parameter("Hair", Board, -1.f, 1.f))
        {
            rig.FindParameter("Hair")->mirrorFlips = true;
            build.Shape("Hair", "Hair Left", 1.f);
            build.Shape("Hair", "Hair Right", -1.f);
        }
        build.OnBoard("Hair", ControlShape::ArrowsX, { 0.f, -1.04f }, { .4f, 0.f }, .1f, "Hair", "", MiddleColor, false, false, Board);
    }
    Box body;
    for (const auto& part : parts) if (!part.head) body.Add(part.box);
    if (!body.Empty())
    {
        shaped([](const Part& part) { return !part.head; }, "Breathe", [&](const Part&, const glm::vec2& at)
        {
            const float up = std::clamp((at.y - body.low.y) / body.Size().y, 0.f, 1.f);
            return at + glm::vec2((at.x - body.Middle().x) * .02f * up, body.Size().y * .02f * up);
        });
        if (build.Parameter("Breath", Board, 0.f, 1.f)) build.Shape("Breath", "Breathe", 1.f);
        build.OnBoard("Breath", ControlShape::Diamond, { -.72f, -.7f }, { 0.f, .16f }, .06f, "", "Breath", MiddleColor, false, false, Board);
    }
    for (auto& parameter : rig.parameters) if (!rig.FindParameter(parameter.mirror)) parameter.mirror.clear();
    rig.MarkConfigurationDirty();
    result.added += build.added;
    result.message = !result.added ? "The character is already rigged; nothing was added." :
        "Rigged " + Counted(parts.size(), "part") + ": " + Counted(warps, "new warp") + ", " + Counted(rig.parameters.size() - parameters, "parameter") + " and " + Counted(rig.controls.size() - controls, "control") + ".";
    if (character.unloaded) result.message += " " + Counted(character.unloaded, "sprite") + " had no image and was left out.";
    if (alike) result.message += " Some parts share a name, and controls only find the first of each: give them their own.";
    if (!character.headGroup) result.message += " Put the head's parts below an object named 'Head' for a control that tilts it.";
    return result;
}
}
