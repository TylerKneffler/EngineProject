#include "Core/Components/Sprite/SpriteWarp.h"
#include "Core/Inspection/IInspectorUi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Engine::Components
{
namespace
{
using JsonValue = Engine::Serialization::JsonValue;
}

SpriteWarp::SpriteWarp()
{
    SetTypeName(COMPONENT_TYPE_NAME(SpriteWarp));
    RegisterField("columns", columns);
    RegisterField("rows", rows);
    RegisterField("subdivisions", subdivisions);
    RegisterField("turnDepth", turnDepth);
    RegisterField("behindHead", behindHead);
}

glm::vec2 SpriteWarp::PointPlace(size_t point) const
{
    const int column = static_cast<int>(point) % (columns + 1), row = static_cast<int>(point) / (columns + 1);
    return { static_cast<float>(column) / static_cast<float>(columns), static_cast<float>(row) / static_cast<float>(rows) };
}

void SpriteWarp::SetGrid(int newColumns, int newRows)
{
    newColumns = std::clamp(newColumns, 1, MaximumCells);
    newRows = std::clamp(newRows, 1, MaximumCells);
    if (newColumns == columns && newRows == rows) return;
    const int oldColumns = columns, oldRows = rows;
    columns = newColumns;
    rows = newRows;
    for (auto& shape : shapes)
    {
        std::vector<glm::vec2> moved(PointCount());
        for (size_t i = 0; i < moved.size(); ++i) moved[i] = Sample(shape.offsets, oldColumns, oldRows, PointPlace(i));
        shape.offsets = std::move(moved);
    }
    MarkConfigurationDirty();
}

void SpriteWarp::SetFrame(glm::vec2 low, glm::vec2 size)
{
    size = glm::max(size, glm::vec2(1e-6f));
    constexpr float Step = .05f, Furthest = .25f;
    for (auto& shape : shapes)
    {
        const auto at = [&](const glm::vec2& place) { return Sample(shape.offsets, columns, rows, place); };
        std::vector<glm::vec2> moved(PointCount());
        for (size_t i = 0; i < moved.size(); ++i)
        {
            // Beyond the old edge it goes on straight for a while: no kink there.
            const glm::vec2 place = low + PointPlace(i) * size, edge = glm::clamp(place, glm::vec2(0.f), glm::vec2(1.f));
            const glm::vec2 past = glm::clamp(place - edge, glm::vec2(-Furthest), glm::vec2(Furthest));
            moved[i] = at(edge);
            if (past.x != 0.f) moved[i] += (at(edge) - at(edge - glm::vec2(std::copysign(Step, past.x), 0.f))) * (std::abs(past.x) / Step);
            if (past.y != 0.f) moved[i] += (at(edge) - at(edge - glm::vec2(0.f, std::copysign(Step, past.y)))) * (std::abs(past.y) / Step);
            moved[i] /= size;
        }
        shape.offsets = std::move(moved);
    }
    MarkConfigurationDirty();
}

const SpriteWarp::Shape* SpriteWarp::FindShape(const std::string& name) const
{
    for (const auto& shape : shapes) if (shape.name == name) return &shape;
    return nullptr;
}
SpriteWarp::Shape* SpriteWarp::FindShape(const std::string& name)
{ return const_cast<Shape*>(static_cast<const SpriteWarp*>(this)->FindShape(name)); }

SpriteWarp::Shape& SpriteWarp::SetShape(const std::string& name, std::vector<glm::vec2> offsets)
{
    auto* shape = FindShape(name);
    if (!shape) { shapes.push_back({ name, 0.f, {} }); shape = &shapes.back(); }
    offsets.resize(PointCount(), glm::vec2(0.f));
    shape->offsets = std::move(offsets);
    MarkConfigurationDirty();
    return *shape;
}

float SpriteWarp::WeightOf(const Shape& shape) const
{
    if (!m_edited.empty()) return shape.name == m_edited ? 1.f : 0.f;
    const auto animated = m_animated.find(shape.name), driven = m_driven.find(shape.name);
    return (animated == m_animated.end() ? shape.weight : animated->second) + (driven == m_driven.end() ? 0.f : driven->second);
}

std::vector<glm::vec2> SpriteWarp::PointOffsets() const
{
    std::vector<glm::vec2> sum(PointCount(), glm::vec2(0.f));
    for (const auto& shape : shapes)
        if (const float weight = WeightOf(shape); weight != 0.f)
            for (size_t i = 0; i < std::min(sum.size(), shape.offsets.size()); ++i) sum[i] += shape.offsets[i] * weight;
    return sum;
}

glm::vec2 SpriteWarp::Sample(const std::vector<glm::vec2>& offsets, int columns, int rows, glm::vec2 place)
{
    if (columns < 1 || rows < 1 || offsets.size() < static_cast<size_t>((columns + 1) * (rows + 1))) return glm::vec2(0.f);
    // Past the edge the curve goes on straight.
    const auto along = [](const auto& at, int count, int i)
    {
        if (i < 0) return at(0) * 2.f - at(1);
        if (i > count) return at(count) * 2.f - at(count - 1);
        return at(i);
    };
    const auto curve = [&](const auto& at, int count, float position)
    {
        const int cell = std::clamp(static_cast<int>(std::floor(position)), 0, count - 1);
        const float t = position - static_cast<float>(cell), t2 = t * t, t3 = t2 * t;
        const glm::vec2 a = along(at, count, cell - 1), b = at(cell), c = at(cell + 1), d = along(at, count, cell + 2);
        return b + (c - a) * (.5f * t) + (a * 2.f - b * 5.f + c * 4.f - d) * (.5f * t2) + (b * 3.f - a - c * 3.f + d) * (.5f * t3);
    };
    const float x = std::clamp(place.x, 0.f, 1.f) * static_cast<float>(columns), y = std::clamp(place.y, 0.f, 1.f) * static_cast<float>(rows);
    return curve([&](int row) { return curve([&](int column) { return offsets[static_cast<size_t>(row * (columns + 1) + column)]; }, columns, x); }, rows, y);
}

bool SpriteWarp::Bends()
{
    std::vector<float> weights;
    weights.reserve(shapes.size());
    for (const auto& shape : shapes) weights.push_back(WeightOf(shape));
    if (weights != m_weights || m_configuration != GetConfigurationRevision() || !m_revision)
    {
        ++m_revision;
        m_configuration = GetConfigurationRevision();
        m_bends = false;
        for (size_t i = 0; i < shapes.size() && !m_bends; ++i)
            m_bends = weights[i] != 0.f && std::any_of(shapes[i].offsets.begin(), shapes[i].offsets.end(), [](const glm::vec2& offset) { return offset != glm::vec2(0.f); });
        m_weights = std::move(weights);
    }
    return m_bends;
}

std::vector<Engine::Model::AnimationVertex> SpriteWarp::BuildVertices() const
{
    using Vertex = Engine::Model::AnimationVertex;
    const auto offsets = PointOffsets();
    const int steps = std::clamp(subdivisions, 1, 8), across = columns * steps, down = rows * steps;
    std::vector<Vertex> corners;
    corners.reserve(static_cast<size_t>((across + 1) * (down + 1)));
    for (int row = 0; row <= down; ++row)
        for (int column = 0; column <= across; ++column)
        {
            const glm::vec2 place(static_cast<float>(column) / static_cast<float>(across), static_cast<float>(row) / static_cast<float>(down));
            const glm::vec2 at = place - .5f + Sample(offsets, columns, rows, place);
            Vertex vertex {};
            vertex.pos[0] = at.x;
            vertex.pos[1] = at.y;
            vertex.normal[2] = -1.f;
            vertex.uv[0] = place.x;
            vertex.uv[1] = 1.f - place.y;
            vertex.tangent[0] = vertex.tangent[3] = 1.f;
            corners.push_back(vertex);
        }
    std::vector<Vertex> vertices;
    vertices.reserve(static_cast<size_t>(across * down) * 6u);
    for (int row = 0; row < down; ++row)
        for (int column = 0; column < across; ++column)
        {
            const size_t low = static_cast<size_t>(row * (across + 1) + column), high = low + static_cast<size_t>(across + 1);
            for (const size_t corner : { low, high + 1, high, low, low + 1, high + 1 }) vertices.push_back(corners[corner]);
        }
    return vertices;
}

void SpriteWarp::Start()
{
    m_animated.clear();
    m_driven.clear();
    m_edited.clear();
}

JsonValue SpriteWarp::Serialize() const
{
    JsonValue result = Component::Serialize(), list = JsonValue::MakeArray();
    for (const auto& shape : shapes)
    {
        JsonValue item = JsonValue::MakeObject(), offsets = JsonValue::MakeArray();
        for (const auto& offset : shape.offsets) offsets.Push(JsonValue(offset.x)).Push(JsonValue(offset.y));
        item.Set("name", JsonValue(shape.name)).Set("weight", JsonValue(shape.weight)).Set("offsets", std::move(offsets));
        list.Push(std::move(item));
    }
    result.Set("shapes", std::move(list));
    return result;
}

void SpriteWarp::Deserialize(const JsonValue& value)
{
    Component::Deserialize(value);
    columns = std::clamp(columns, 1, MaximumCells);
    rows = std::clamp(rows, 1, MaximumCells);
    subdivisions = std::clamp(subdivisions, 1, 8);
    if (value.Has("shapes"))
    {
        shapes.clear();
        const JsonValue& list = value["shapes"];
        for (size_t i = 0; i < list.ArraySize(); ++i)
        {
            const JsonValue& item = list.ArrayAt(i);
            Shape shape;
            shape.name = item["name"].IsNumber() ? std::to_string(item["name"].AsInt()) : item["name"].AsString();
            shape.weight = item["weight"].AsFloat();
            const JsonValue& offsets = item["offsets"];
            for (size_t j = 0; j + 1 < offsets.ArraySize(); j += 2)
            {
                const glm::vec2 offset(offsets.ArrayAt(j).AsFloat(), offsets.ArrayAt(j + 1).AsFloat());
                shape.offsets.push_back(std::isfinite(offset.x) && std::isfinite(offset.y) ? offset : glm::vec2(0.f));
            }
            shape.offsets.resize(PointCount(), glm::vec2(0.f));
            shapes.push_back(std::move(shape));
        }
    }
    MarkConfigurationDirty();
}

bool SpriteWarp::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = false;
    int cells[2] { columns, rows };
    const bool acrossChanged = ui.SliderInt("Columns", &cells[0], 1, MaximumCells);
    if (ui.SliderInt("Rows", &cells[1], 1, MaximumCells) || acrossChanged) { SetGrid(cells[0], cells[1]); changed = true; }
    changed = ui.SliderInt("Subdivisions", &subdivisions, 1, 8) || changed;
    if (ui.IsItemHovered()) ui.Tooltip("Quads drawn along the side of a cell: more bend more smoothly");
    changed = ui.DragFloat("Turn Depth", &turnDepth, .01f, -2.f, 4.f) || changed;
    if (ui.IsItemHovered()) ui.Tooltip("How far it stands off the head's surface, in head radii. 'Rebuild Head Turn' on the Control Rig reads it.");
    changed = ui.Checkbox("Behind Head", &behindHead) || changed;
    size_t removed = shapes.size();
    for (size_t i = 0; i < shapes.size(); ++i)
    {
        auto& shape = shapes[i];
        ui.PushId(&shape);
        changed = ui.DragFloat((shape.name + "###weight").c_str(), &shape.weight, .01f, -1.f, 1.f) || changed;
        ui.SameLineRight(24.f);
        if (ui.Button("X")) removed = i;
        if (ui.IsItemHovered()) ui.Tooltip("Remove this shape");
        char name[128];
        std::snprintf(name, sizeof(name), "%s", shape.name.c_str());
        if (ui.InputTextSubmit("Name", name, sizeof(name)) && name[0] && !FindShape(name)) { shape.name = name; changed = true; }
        ui.PopId();
    }
    if (removed < shapes.size()) { shapes.erase(shapes.begin() + static_cast<std::ptrdiff_t>(removed)); changed = true; }
    if (ui.Button("Add Shape"))
    {
        std::string name = "Shape";
        for (int number = 2; FindShape(name); ++number) name = "Shape " + std::to_string(number);
        SetShape(name, {});
        changed = true;
    }
    if (shapes.empty()) ui.DisabledLabel("Add a shape, then 'Edit warp' in the Scene View moves its points.");
    if (changed) MarkConfigurationDirty();
    return changed;
}
}
