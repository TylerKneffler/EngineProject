#pragma once

#include <string>
#include <vector>

namespace Engine::Components
{
// A road's cross-section (.md/todo.md "Road system"): its lanes from the left
// edge to the right edge, looking along the road (its path's start toward its
// end). Written as a compact spec, one token per lane, separated by spaces:
//   T3.3>   travel lane, 3.3 m, traffic along the road (> forward, < backward,
//           no arrow both ways)
//   P2.4    parking lane      B1.5  bike lane      M1.0  median
//   S0.6    shoulder          W3.0  sidewalk (outside the roadbed: not paved
//                                   by the road, kept for curbs and profiles)
// and optional separators between two lanes overriding the default line:
//   |  solid white    :  dashed white    ||  double yellow    -  no line
// e.g. "P2.4 T3.3< T3.3> P2.4" (a two-way street with parking) or
// "P2.4 T3.3> T3.3> T3.3> P2.4" (a one-way avenue).
struct RoadLane
{
    enum class Type { Travel, Parking, Bike, Median, Shoulder, Sidewalk };
    Type type = Type::Travel;
    float width = 3.3f;
    int direction = 0; // +1 forward (along the road), -1 backward, 0 both or none
};

// A painted line along the road: its centre's offset from the roadbed's
// centre (metres, + to the right looking along the road), width, pattern and
// colour.
struct RoadLineSpec
{
    enum class Pattern { Solid, Dashed };
    enum class Colour { White, Yellow };
    float offset = 0.f;
    float width = .12f;
    Pattern pattern = Pattern::Solid;
    Colour colour = Colour::White;
};

struct RoadProfile
{
    std::vector<RoadLane> lanes;
    // Separator overrides between lane i and i + 1 ("" = the default rule).
    std::vector<std::string> separators;

    // Paved width: every lane but the sidewalks.
    float RoadbedWidth() const;
    // Offsets (from the roadbed centre, + right) of the lanes carrying traffic
    // forward and backward: [low, high], low > high when there are none.
    void TrafficSpan(int direction, float& low, float& high) const;
    // The painted lines (default rules, NYC practice): dashed white between
    // travel lanes of one direction, double yellow between opposite ones and
    // along medians, solid white beside bike lanes and shoulders, none beside
    // parking.
    std::vector<RoadLineSpec> Lines(float lineWidth = .12f, float doubleGap = .12f) const;
};

// Parses a spec (above). False with a message on an unknown token or width.
bool ParseRoadProfile(const std::string& spec, RoadProfile& profile, std::string* error = nullptr);
std::string FormatRoadProfile(const RoadProfile& profile);
// The same road seen from its other end (a path drawn the other way): lanes
// and separators in reverse order, traffic directions flipped. An empty or
// unreadable spec comes back as it is.
std::string ReverseRoadSpec(const std::string& spec);
}
