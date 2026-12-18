#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace Engine::Components
{
// A 2D shape (Physics2D::World), in the object's local XY plane: its position, rotation and scale apply.
// It belongs to the RigidBody2D on the object or its nearest parent with one; without one it is static.
//   Box      size (width, height) round offset
//   Circle   radius round offset
//   Capsule  size: width (the diameter) and height (end to end), upright; Horizontal lays it down
//   Polygon  points, convex, at most 8 (a concave or longer list uses its convex hull, with a warning)
//   Edge     points joined by segments, closed with Loop; collides on both sides, no area
//   Tilemap  the outline of the Tilemap's painted cells on the same object (solidTiles picks which tiles),
//            as closed loops with straight runs merged, so bodies slide along without catching on cell seams;
//            collides from outside only, no area (best on a static object)
class Collider2D : public Engine::Core::Component
{
public:
    Collider2D();
    bool RequiresUpdate() const override { return false; }

    // Box, Circle, Capsule, Polygon, Edge or Tilemap.
    PROPERTY(Inspector, EditAnywhere, Category = "Collider 2D")
    std::string shape = "Box";
    PROPERTY(Inspector, EditAnywhere, Category = "Collider 2D")
    glm::vec3 offset { 0.f, 0.f, 0.f };
    PROPERTY(Inspector, EditAnywhere, Category = "Collider 2D")
    glm::vec3 size { 1.f, 1.f, 0.f };
    PROPERTY(Inspector, EditAnywhere, Category = "Collider 2D", ClampMin = "0")
    float radius = 0.5f;
    PROPERTY(Inspector, EditAnywhere, Category = "Collider 2D")
    bool horizontal = false;
    // "x,y; x,y; ..." in local units, for Polygon and Edge.
    PROPERTY(Inspector, EditAnywhere, Category = "Collider 2D")
    std::string points = "-0.5,-0.5; 0.5,-0.5; 0,0.5";
    PROPERTY(Inspector, EditAnywhere, Category = "Collider 2D")
    bool loop = false;
    // For Tilemap: the tiles that collide, as numbers and ranges ("0-3, 7"); empty: every tile.
    PROPERTY(Inspector, EditAnywhere, Category = "Collider 2D")
    std::string solidTiles;
    // Mass per area (kg per square unit); 0 on all of a body's colliders makes it weigh 1 kg.
    PROPERTY(Inspector, EditAnywhere, Category = "Collider 2D", ClampMin = "0")
    float density = 1.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Collider 2D", ClampMin = "0")
    float friction = 0.6f;
    // Bounce, 0 to 1.
    PROPERTY(Inspector, EditAnywhere, Category = "Collider 2D", ClampMin = "0")
    float restitution = 0.f;
    // Reports overlaps, pushes nothing.
    PROPERTY(Inspector, EditAnywhere, Category = "Collider 2D")
    bool isTrigger = false;
    // A platform: bodies pass through from below and the sides and land on top (its local up).
    PROPERTY(Inspector, EditAnywhere, Category = "Collider 2D")
    bool oneWay = false;
    // Collision layer 0..31; it collides with the layers set in collidesWith (a bit mask, -1 all).
    PROPERTY(Inspector, EditAnywhere, Category = "Collider 2D", ClampMin = "0", ClampMax = "31")
    int layer = 0;
    PROPERTY(Inspector, EditAnywhere, Category = "Collider 2D")
    int collidesWith = -1;

    enum class Shape { Box, Circle, Capsule, Polygon, Edge, Tilemap };
    Shape GetShape() const;
    static const char* ShapeName(Shape shape);
    // The points, parsed; false (and what is wrong) for text that is not x,y pairs.
    bool GetPoints(std::vector<glm::vec2>& out, std::string* error = nullptr) const;
    // Whether a tile collides (solidTiles); false and the reason for text that is not numbers and ranges.
    bool ParseSolidTiles(std::vector<std::pair<int, int>>& ranges, std::string* error = nullptr) const;

    void Deserialize(const JsonValue& value) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;

    // Physics2D::World's bookkeeping: the serial, and a one-way platform's up on its body.
    uint64_t physicsSerial = 0;
    glm::vec2 oneWayUp { 0.f, 1.f };
};
}
