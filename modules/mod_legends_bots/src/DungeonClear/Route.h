#ifndef LEGENDS_BOTS_DUNGEON_CLEAR_ROUTE_H
#define LEGENDS_BOTS_DUNGEON_CLEAR_ROUTE_H

// Dungeon Clear routes. They are stored in the world database (legends_dungeon_route,
// _segment, _point and _unit; see data/sql/world/DungeonRoutes) and assembled and checked
// here without game headers, so a broken route is refused with a reason instead of
// misbehaving in an instance. The adapter adds the checks that need game data.

#include "Planner.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace LegendsBots::DungeonClear
{
enum class SegmentKind { Path, Boss };

// A Path segment is a navmesh polyline; the adapter fills in walkable points between
// anchors and pulls allowlisted units near it in route order. A Boss segment pulls one
// boss from a fixed tank spot once its patrol brings it within reach.
struct Segment
{
    std::string name;
    SegmentKind kind = SegmentKind::Path;
    std::vector<Point> anchors;
    std::vector<uint32_t> entries;
    std::vector<uint32_t> avoid;
    float corridor = 26.0f;
    uint32_t boss = 0;
    Point tankSpot;
    Point partySpot;
    float pullRange = 29.0f;
    uint32_t encounterData = 0;  // InstanceScript::GetData(id) reads DONE once the boss is killed
    float minPull = 0.0f;        // path: closest the tank may stand to a pack before the pull; 0 = planner default
};

struct Route
{
    uint32_t id = 0;
    uint32_t map = 0;
    uint32_t difficulty = 0;
    std::string name;
    uint8_t minLevel = 0;
    std::vector<Segment> segments;
};

// Rows as stored in the world database.
struct RouteRow
{
    uint32_t id = 0;
    uint32_t map = 0;
    uint32_t difficulty = 0;
    std::string name;
    uint32_t minLevel = 0;
    bool enabled = true;
};

struct SegmentRow
{
    uint32_t route = 0;
    uint32_t segment = 0;
    std::string name;
    std::string kind;  // "path" or "boss"
    float corridor = 0.0f;
    uint32_t boss = 0;
    Point tank;
    Point party;
    float pullRange = 0.0f;
    uint32_t encounterData = 0;
    float minPull = 0.0f;
};

struct PointRow
{
    uint32_t route = 0;
    uint32_t segment = 0;
    uint32_t point = 0;
    Point at;
};

struct UnitRow
{
    uint32_t route = 0;
    uint32_t segment = 0;
    uint32_t entry = 0;
    std::string role;  // "pull" or "avoid"
};

// A route that ends with a boss runs the whole dungeon: finishing it means its last boss is done.
inline bool CompletesDungeon(Route const& route)
{
    return !route.segments.empty() && route.segments.back().kind == SegmentKind::Boss;
}

// "Prince Keleseth is defeated.", "Skarvald the Constructor and Dalronn the Controller are defeated."
inline std::string Defeated(std::string const& boss)
{
    return boss + (boss.find(" and ") != std::string::npos ? " are" : " is") + " defeated.";
}

inline std::string Describe(uint32_t id, std::string const& name)
{
    return "route " + std::to_string(id) + (name.empty() ? std::string() : " (" + name + ")");
}

// Structure rules every route must meet before it may run.
inline std::vector<std::string> Check(Route const& route)
{
    std::vector<std::string> problems;
    auto const fail = [&](std::string const& where, std::string const& what)
    {
        problems.push_back(where.empty() ? what : where + ": " + what);
    };
    if (route.name.empty())
        fail("", "has no name");
    if (route.minLevel < 1 || route.minLevel > 90)
        fail("", "minimum level must be 1-90");
    if (route.segments.empty())
        fail("", "has no segments");
    std::set<uint32_t> bosses;
    for (Segment const& segment : route.segments)
        if (segment.kind == SegmentKind::Boss && segment.boss)
            bosses.insert(segment.boss);
    for (size_t i = 0; i < route.segments.size(); ++i)
    {
        Segment const& segment = route.segments[i];
        std::string const where = "segment " + std::to_string(i) + " (" + segment.name + ")";
        if (segment.name.empty())
            fail(where, "has no name");
        for (uint32_t entry : segment.entries)
        {
            if (std::find(segment.avoid.begin(), segment.avoid.end(), entry) != segment.avoid.end())
                fail(where, "unit " + std::to_string(entry) + " is both pulled and avoided");
            if (bosses.count(entry))
                fail(where, "unit " + std::to_string(entry) + " is a boss of this route and may not be pulled as trash");
        }
        if (segment.kind == SegmentKind::Path)
        {
            if (segment.anchors.size() < 2)
                fail(where, "a path needs at least two points");
            for (size_t k = 1; k < segment.anchors.size(); ++k)
                if (Distance(segment.anchors[k - 1], segment.anchors[k]) > 400.0f)
                    fail(where, "points " + std::to_string(k - 1) + " and " + std::to_string(k) + " are over 400 yards apart");
            if (segment.corridor < 5.0f || segment.corridor > 60.0f)
                fail(where, "corridor must be 5-60 yards");
            if (segment.boss)
                fail(where, "a path segment has no boss");
            if (segment.minPull != 0.0f && (segment.minPull < 8.0f || segment.minPull > 19.0f))
                fail(where, "the closest pull distance must be 0 (default) or 8-19 yards");
        }
        else
        {
            if (!segment.boss)
                fail(where, "a boss segment needs a boss entry");
            if (!segment.anchors.empty() || !segment.entries.empty())
                fail(where, "a boss segment has no points or pulled units");
            if (segment.pullRange < 5.0f || segment.pullRange > 40.0f)
                fail(where, "pull range must be 5-40 yards");
            Point const zero;
            if (Distance(segment.tankSpot, zero) < 0.01f || Distance(segment.partySpot, zero) < 0.01f)
                fail(where, "a boss segment needs a tank spot and a party spot");
            else if (Distance2d(segment.tankSpot, segment.partySpot) > 40.0f)
                fail(where, "the party spot is over 40 yards from the tank spot");
        }
    }
    return problems;
}

struct Assembly
{
    std::vector<Route> routes;          // enabled routes that passed every check
    std::vector<uint32_t> disabled;     // routes switched off by their enabled flag
    std::vector<std::string> problems;  // one line per refused route or stray row
};

// Builds routes from database rows. A route with any problem is left out whole.
inline Assembly Assemble(std::vector<RouteRow> const& routeRows, std::vector<SegmentRow> const& segmentRows,
    std::vector<PointRow> const& pointRows, std::vector<UnitRow> const& unitRows)
{
    Assembly out;
    std::map<uint32_t, RouteRow const*> byId;
    for (RouteRow const& row : routeRows)
        if (!byId.emplace(row.id, &row).second)
            out.problems.push_back(Describe(row.id, row.name) + ": duplicate route id");
    std::map<uint32_t, std::vector<std::string>> trouble;
    auto const known = [&](uint32_t route, char const* table)
    {
        if (byId.count(route))
            return true;
        out.problems.push_back(std::string(table) + " rows refer to missing route " + std::to_string(route));
        return false;
    };
    std::map<uint32_t, std::map<uint32_t, SegmentRow const*>> segments;
    for (SegmentRow const& row : segmentRows)
        if (known(row.route, "legends_dungeon_segment") && !segments[row.route].emplace(row.segment, &row).second)
            trouble[row.route].push_back("segment " + std::to_string(row.segment) + " is listed twice");
    std::map<uint32_t, std::map<uint32_t, std::map<uint32_t, Point>>> points;
    for (PointRow const& row : pointRows)
        if (known(row.route, "legends_dungeon_point") && !points[row.route][row.segment].emplace(row.point, row.at).second)
            trouble[row.route].push_back("segment " + std::to_string(row.segment) + " point " + std::to_string(row.point) + " is listed twice");
    std::map<uint32_t, std::vector<UnitRow const*>> units;
    for (UnitRow const& row : unitRows)
        if (known(row.route, "legends_dungeon_unit"))
            units[row.route].push_back(&row);

    std::map<std::pair<uint32_t, uint32_t>, uint32_t> claimed;
    for (auto const& [id, row] : byId)
    {
        if (!row->enabled)
        {
            out.disabled.push_back(id);
            continue;
        }
        std::vector<std::string> problems = trouble[id];
        Route route;
        route.id = id;
        route.map = row->map;
        route.difficulty = row->difficulty;
        route.name = row->name;
        route.minLevel = uint8_t(std::min<uint32_t>(row->minLevel, 255));
        if (row->minLevel > 255)
            problems.push_back("minimum level must be 1-90");
        uint32_t expected = 0;
        for (auto const& [number, segmentRow] : segments[id])
        {
            if (number != expected++)
            {
                problems.push_back("segments must be numbered 0, 1, 2... without gaps");
                break;
            }
            Segment segment;
            segment.name = segmentRow->name;
            if (segmentRow->kind == "path")
                segment.kind = SegmentKind::Path;
            else if (segmentRow->kind == "boss")
                segment.kind = SegmentKind::Boss;
            else
                problems.push_back("segment " + std::to_string(number) + " has unknown kind '" + segmentRow->kind + "'");
            segment.corridor = segmentRow->corridor;
            segment.boss = segmentRow->boss;
            segment.tankSpot = segmentRow->tank;
            segment.partySpot = segmentRow->party;
            segment.pullRange = segmentRow->pullRange;
            segment.encounterData = segmentRow->encounterData;
            segment.minPull = segmentRow->minPull;
            uint32_t expectedPoint = 0;
            for (auto const& [pointNumber, at] : points[id][number])
            {
                if (pointNumber != expectedPoint++)
                {
                    problems.push_back("segment " + std::to_string(number) + " points must be numbered 0, 1, 2... without gaps");
                    break;
                }
                segment.anchors.push_back(at);
            }
            route.segments.push_back(std::move(segment));
        }
        for (auto const& [number, unused] : points[id])
            if (number >= route.segments.size())
                problems.push_back("points refer to missing segment " + std::to_string(number));
        for (UnitRow const* unit : units[id])
        {
            if (unit->segment >= route.segments.size())
            {
                problems.push_back("units refer to missing segment " + std::to_string(unit->segment));
                continue;
            }
            Segment& segment = route.segments[unit->segment];
            if (unit->role == "pull")
                segment.entries.push_back(unit->entry);
            else if (unit->role == "avoid")
                segment.avoid.push_back(unit->entry);
            else
                problems.push_back("unit " + std::to_string(unit->entry) + " has unknown role '" + unit->role + "'");
        }
        for (Segment& segment : route.segments)
        {
            std::sort(segment.entries.begin(), segment.entries.end());
            std::sort(segment.avoid.begin(), segment.avoid.end());
        }
        if (problems.empty())
        {
            problems = Check(route);
            auto const key = std::make_pair(route.map, route.difficulty);
            if (claimed.count(key))
                problems.push_back("map " + std::to_string(route.map) + " difficulty " + std::to_string(route.difficulty) +
                    " already has route " + std::to_string(claimed[key]));
        }
        if (!problems.empty())
        {
            for (std::string const& problem : problems)
                out.problems.push_back(Describe(id, row->name) + ": " + problem);
            continue;
        }
        claimed[{route.map, route.difficulty}] = id;
        out.routes.push_back(std::move(route));
    }
    return out;
}

// LegendsBots.DungeonClear.Routes: "*" for every loaded route, or map:difficulty pairs
// separated by commas or spaces ("574:1, 36:1"). Unreadable entries are reported and ignored.
struct RouteFilter
{
    bool all = false;
    std::set<std::pair<uint32_t, uint32_t>> pairs;
    std::vector<std::string> problems;

    bool Allows(uint32_t map, uint32_t difficulty) const { return all || pairs.count({map, difficulty}); }
};

inline RouteFilter ParseRouteFilter(std::string const& text)
{
    RouteFilter filter;
    std::string spaced = text;
    std::replace(spaced.begin(), spaced.end(), ',', ' ');
    std::istringstream in(spaced);
    std::string token;
    while (in >> token)
    {
        if (token == "*")
        {
            filter.all = true;
            continue;
        }
        size_t const colon = token.find(':');
        auto const digits = [](std::string const& s)
        {
            return !s.empty() && s.size() <= 5 && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c); });
        };
        if (colon == std::string::npos || !digits(token.substr(0, colon)) || !digits(token.substr(colon + 1)))
        {
            filter.problems.push_back("'" + token + "' is not map:difficulty");
            continue;
        }
        filter.pairs.insert({uint32_t(std::stoul(token.substr(0, colon))), uint32_t(std::stoul(token.substr(colon + 1)))});
    }
    return filter;
}
}

#endif
