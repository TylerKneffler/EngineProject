#pragma once

#include "Core/Component.h"
#include "Core/Model/MeshData.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Engine::Components
{
// Bends the Sprite on the same object: a grid of points over the image, and
// named shapes that move them. Shapes blend by weight like a mesh's morphs, so a
// ControlRig drives them and clips key them. For characters made of drawn
// layers: a head that turns, a lid that closes, hair that swings.
class SpriteWarp final : public Engine::Core::Component
{
public:
    struct Shape
    {
        std::string name;
        float weight = 0.f;             // while nothing animates it
        // From the bottom left, row by row, in fractions of the sprite's width and height.
        std::vector<glm::vec2> offsets;
    };
    static constexpr int MaximumCells = 24;

    SpriteWarp();
    int columns = 4, rows = 4;          // cells; one point more each way
    int subdivisions = 3;               // drawn quads along a cell's side: the grid's lines are curves
    // For the turning head (SpriteRigBuilder): how far this part stands off the
    // head's surface, in head radii, and whether it hangs behind the head.
    float turnDepth = 0.f;
    bool behindHead = false;
    std::vector<Shape> shapes;

    bool RequiresUpdate() const override { return false; }
    size_t PointCount() const { return static_cast<size_t>((columns + 1) * (rows + 1)); }
    // A point's place at rest, 0 to 1 from the bottom left.
    glm::vec2 PointPlace(size_t point) const;
    // Keeps the shapes: their curves are read at the new points.
    void SetGrid(int columns, int rows);
    // The image shows another part now, `low` and `size` in fractions of what it showed: more was drawn, or less.
    // Everything that was there goes on moving as it did.
    void SetFrame(glm::vec2 low, glm::vec2 size);
    Shape* FindShape(const std::string& name);
    const Shape* FindShape(const std::string& name) const;
    // Replaces or adds one. Missing offsets are 0.
    Shape& SetShape(const std::string& name, std::vector<glm::vec2> offsets);

    // As MaterialPropertyMorph's: from clips, and what a ControlRig adds.
    void SetAnimatedMorphWeights(const std::unordered_map<std::string, float>& weights) { m_animated = weights; }
    void SetDrivenMorphWeights(const std::unordered_map<std::string, float>& weights) { m_driven = weights; }
    float WeightOf(const Shape& shape) const;
    // The editor shows this shape alone and fully while its points are moved. Not saved.
    void SetEditedShape(const std::string& name) { m_edited = name; }

    // How far the image has moved at a place from 0 to 1. Points, then curves between them.
    std::vector<glm::vec2> PointOffsets() const;
    static glm::vec2 Sample(const std::vector<glm::vec2>& offsets, int columns, int rows, glm::vec2 place);
    // Whether any shape bends the sprite now, and a number that changes with its form.
    bool Bends();
    uint64_t FormRevision() const { return m_revision; }
    std::vector<Engine::Model::AnimationVertex> BuildVertices() const;

    void Start() override;
    JsonValue Serialize() const override;
    void Deserialize(const JsonValue& value) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;

private:
    std::unordered_map<std::string, float> m_animated, m_driven;
    std::string m_edited;
    std::vector<float> m_weights;       // of the form m_revision stands for
    uint64_t m_revision = 0, m_configuration = 0;
    bool m_bends = false;
};
}
