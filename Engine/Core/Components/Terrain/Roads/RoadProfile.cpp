#include "Core/Components/Terrain/Roads/RoadProfile.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>

namespace Engine::Components
{
namespace
{
bool IsSeparator(const std::string& token)
{
    return token == "|" || token == ":" || token == "||" || token == "-";
}

bool Paved(RoadLane::Type type) { return type != RoadLane::Type::Sidewalk; }
}

bool ParseRoadProfile(const std::string& spec, RoadProfile& profile, std::string* error)
{
    RoadProfile parsed;
    std::istringstream in(spec);
    std::string token, pending;
    const auto fail = [&](const std::string& message)
    {
        if (error) *error = message;
        return false;
    };
    while (in >> token)
    {
        if (IsSeparator(token))
        {
            if (parsed.lanes.empty()) return fail("separator '" + token + "' before the first lane");
            pending = token;
            continue;
        }
        RoadLane lane;
        switch (token[0])
        {
        case 'T': case 't': lane.type = RoadLane::Type::Travel; break;
        case 'P': case 'p': lane.type = RoadLane::Type::Parking; break;
        case 'B': case 'b': lane.type = RoadLane::Type::Bike; break;
        case 'M': case 'm': lane.type = RoadLane::Type::Median; break;
        case 'S': case 's': lane.type = RoadLane::Type::Shoulder; break;
        case 'W': case 'w': lane.type = RoadLane::Type::Sidewalk; break;
        default: return fail("unknown lane '" + token + "' (T, P, B, M, S or W and a width)");
        }
        std::string rest = token.substr(1);
        if (!rest.empty() && (rest.back() == '>' || rest.back() == '<'))
        {
            lane.direction = rest.back() == '>' ? 1 : -1;
            rest.pop_back();
        }
        char* end = nullptr;
        lane.width = std::strtof(rest.c_str(), &end);
        if (rest.empty() || !end || *end != '\0' || !std::isfinite(lane.width) || lane.width <= 0.f ||
            lane.width > 50.f)
            return fail("lane '" + token + "' needs a width in metres (0-50)");
        if (!parsed.lanes.empty()) parsed.separators.push_back(pending);
        pending.clear();
        parsed.lanes.push_back(lane);
    }
    if (!pending.empty()) return fail("separator '" + pending + "' after the last lane");
    if (parsed.lanes.empty()) return fail("no lanes");
    if (parsed.RoadbedWidth() <= 0.f) return fail("no paved lanes");
    profile = std::move(parsed);
    return true;
}

std::string FormatRoadProfile(const RoadProfile& profile)
{
    std::ostringstream out;
    for (size_t i = 0; i < profile.lanes.size(); ++i)
    {
        if (i)
        {
            out << ' ';
            if (i - 1 < profile.separators.size() && !profile.separators[i - 1].empty())
                out << profile.separators[i - 1] << ' ';
        }
        const auto& lane = profile.lanes[i];
        static const char letters[] = {'T', 'P', 'B', 'M', 'S', 'W'};
        out << letters[static_cast<int>(lane.type)] << lane.width;
        if (lane.direction) out << (lane.direction > 0 ? '>' : '<');
    }
    return out.str();
}

std::string ReverseRoadSpec(const std::string& spec)
{
    RoadProfile profile;
    if (spec.empty() || !ParseRoadProfile(spec, profile)) return spec;
    std::reverse(profile.lanes.begin(), profile.lanes.end());
    std::reverse(profile.separators.begin(), profile.separators.end());
    for (auto& lane : profile.lanes) lane.direction = -lane.direction;
    return FormatRoadProfile(profile);
}

float RoadProfile::RoadbedWidth() const
{
    float width = 0.f;
    for (const auto& lane : lanes)
        if (Paved(lane.type)) width += lane.width;
    return width;
}

void RoadProfile::TrafficSpan(int direction, float& low, float& high) const
{
    low = 1.f; high = -1.f;
    float left = -RoadbedWidth() * .5f;
    for (const auto& lane : lanes)
    {
        if (!Paved(lane.type)) continue;
        const float right = left + lane.width;
        if (lane.type == RoadLane::Type::Travel && (lane.direction == direction || lane.direction == 0))
        {
            if (low > high) { low = left; high = right; }
            else { low = std::min(low, left); high = std::max(high, right); }
        }
        left = right;
    }
}

std::vector<RoadLineSpec> RoadProfile::Lines(float lineWidth, float doubleGap) const
{
    using Type = RoadLane::Type;
    std::vector<RoadLineSpec> lines;
    const auto add = [&](float offset, RoadLineSpec::Pattern pattern, RoadLineSpec::Colour colour)
    {
        RoadLineSpec line;
        line.offset = offset; line.width = lineWidth; line.pattern = pattern; line.colour = colour;
        lines.push_back(line);
    };
    const auto doubleYellow = [&](float offset)
    {
        add(offset - (doubleGap + lineWidth) * .5f, RoadLineSpec::Pattern::Solid, RoadLineSpec::Colour::Yellow);
        add(offset + (doubleGap + lineWidth) * .5f, RoadLineSpec::Pattern::Solid, RoadLineSpec::Colour::Yellow);
    };
    // Paved lanes only, with the separator before each.
    std::vector<size_t> paved;
    for (size_t i = 0; i < lanes.size(); ++i)
        if (Paved(lanes[i].type)) paved.push_back(i);
    float left = -RoadbedWidth() * .5f;
    for (size_t k = 0; k < paved.size(); ++k)
    {
        const RoadLane& lane = lanes[paved[k]];
        const float boundary = left + lane.width;
        left = boundary;
        if (k + 1 == paved.size()) break;
        const RoadLane& next = lanes[paved[k + 1]];
        // An explicit separator only between neighbours in the spec.
        std::string separator;
        if (paved[k + 1] == paved[k] + 1 && paved[k] < separators.size()) separator = separators[paved[k]];
        if (separator == "-") continue;
        if (separator == "|") { add(boundary, RoadLineSpec::Pattern::Solid, RoadLineSpec::Colour::White); continue; }
        if (separator == ":") { add(boundary, RoadLineSpec::Pattern::Dashed, RoadLineSpec::Colour::White); continue; }
        if (separator == "||") { doubleYellow(boundary); continue; }
        const bool travel = lane.type == Type::Travel, nextTravel = next.type == Type::Travel;
        if (travel && nextTravel)
        {
            if (lane.direction != 0 && next.direction != 0 && lane.direction != next.direction)
                doubleYellow(boundary);
            else
                add(boundary, RoadLineSpec::Pattern::Dashed, RoadLineSpec::Colour::White);
        }
        else if (lane.type == Type::Median || next.type == Type::Median)
        {
            if (travel || nextTravel)
                add(boundary, RoadLineSpec::Pattern::Solid, RoadLineSpec::Colour::Yellow);
        }
        else if (lane.type == Type::Bike || next.type == Type::Bike ||
                 lane.type == Type::Shoulder || next.type == Type::Shoulder)
        {
            if (travel || nextTravel)
                add(boundary, RoadLineSpec::Pattern::Solid, RoadLineSpec::Colour::White);
        }
    }
    return lines;
}
}
