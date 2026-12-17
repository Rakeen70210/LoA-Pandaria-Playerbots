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
enum class SegmentKind { Path, Boss, Interact, Wait, Drop };

// A Path segment is a navmesh polyline; the adapter fills in walkable points between
// anchors and pulls allowlisted units near it in route order. A Boss segment pulls one
// boss from a fixed tank spot once its patrol brings it within reach. An Interact segment
// has the tank use a game object (a lever, a gong) from its tank spot while the party waits
// at its party spot, then waits for the result. A Wait segment holds the party (at its spots,
// or where the previous segment left it) until a door opens, instance data reads a value or
// a unit becomes attackable. Interact and Wait pause the run once `timeout` runs out. A Drop
// segment crosses a ledge the navmesh does not join (Wailing Caverns: the way onto Lord Serpentis's
// ramp is a step down): the party gathers at the tank spot, the top of the ledge, and every bot
// steps off straight to the party spot, the landing below, as a player would.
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
    bool clear = false;          // path: every listed unit must die (an event needs them), nothing is left alone
    bool hold = false;           // path: the tank holds its ground here (as on LegendsBots.DungeonClear.HoldPullSpot routes)
    uint32_t object = 0;         // interact: the game object the tank uses
    uint32_t door = 0;           // interact, wait: a game object (a door) that must be open to go on
    uint32_t waitValue = 3;      // interact, wait: the value instance data `encounterData` must read (3 = DONE)
    uint32_t timeout = 0;        // interact, wait: seconds before the run pauses; 0 = 60
};

// Boss and interact segments, and wait segments that give them, have a tank spot and a party spot.
inline bool HasSpots(Segment const& segment)
{
    Point const zero;
    return Distance(segment.tankSpot, zero) >= 0.01f || Distance(segment.partySpot, zero) >= 0.01f;
}

inline uint32_t TimeoutSeconds(Segment const& segment)
{
    return segment.timeout ? segment.timeout : 60;
}

// What a wait or interact segment is waiting for, from what the adapter observed; empty once
// every condition holds. An interact segment with no condition of its own waits for its object
// to leave the state it was spawned in.
struct Observed
{
    bool doorOpen = false;
    uint32_t data = 0;
    bool unitReady = false;     // alive and attackable, or dead
    bool objectChanged = false;
    std::string doorName;
    std::string unitName;
    std::string objectName;
};

inline std::string Pending(Segment const& segment, Observed const& seen)
{
    std::vector<std::string> waits;
    if (segment.door && !seen.doorOpen)
        waits.push_back((seen.doorName.empty() ? std::string("the door") : seen.doorName) + " to open");
    if (segment.encounterData && seen.data != segment.waitValue)
        waits.push_back("instance data " + std::to_string(segment.encounterData) + " to read " + std::to_string(segment.waitValue) +
            " (now " + std::to_string(seen.data) + ")");
    if (segment.kind == SegmentKind::Wait && segment.boss && !seen.unitReady)
        waits.push_back((seen.unitName.empty() ? std::string("the unit") : seen.unitName) + " to become attackable");
    if (segment.kind == SegmentKind::Interact && !segment.door && !segment.encounterData && !seen.objectChanged)
        waits.push_back((seen.objectName.empty() ? std::string("the object") : seen.objectName) + " to change");
    std::string out;
    for (size_t i = 0; i < waits.size(); ++i)
        out += (i == 0 ? "" : i + 1 == waits.size() ? " and " : ", ") + waits[i];
    return out;
}

struct Route
{
    uint32_t id = 0;
    uint32_t map = 0;
    uint32_t difficulty = 0;
    std::string name;
    uint8_t minLevel = 0;
    std::string wing;  // shared maps: each wing of the dungeon is its own route on the same map and difficulty
    bool partial = false;  // stops before the dungeon's last boss (Wailing Caverns: Mutanus needs the Naralex escort)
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
    std::string wing;
    bool partial = false;
};

struct SegmentRow
{
    uint32_t route = 0;
    uint32_t segment = 0;
    std::string name;
    std::string kind;  // "path", "boss", "interact", "wait" or "drop"
    float corridor = 0.0f;
    uint32_t boss = 0;
    Point tank;
    Point party;
    float pullRange = 0.0f;
    uint32_t encounterData = 0;
    float minPull = 0.0f;
    uint32_t object = 0;
    uint32_t door = 0;
    uint32_t waitValue = 3;
    uint32_t timeout = 0;
    bool clear = false;
    bool hold = false;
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

// A route that ends with a boss (and at most interact and wait segments after it, an exit door, say)
// runs the whole dungeon: finishing it means its last boss is done. A partial route never does.
inline bool CompletesDungeon(Route const& route)
{
    if (route.partial)
        return false;
    for (auto it = route.segments.rbegin(); it != route.segments.rend(); ++it)
        if (it->kind == SegmentKind::Boss)
            return true;
        else if (it->kind == SegmentKind::Path || it->kind == SegmentKind::Drop)
            return false;
    return false;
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
        bool const usesWait = segment.kind == SegmentKind::Interact || segment.kind == SegmentKind::Wait;
        if (segment.clear && segment.kind != SegmentKind::Path)
            fail(where, "only a path segment can be one that must be cleared");
        if (segment.hold && segment.kind != SegmentKind::Path)
            fail(where, "only a path segment can hold its ground");
        if (!usesWait && (segment.object || segment.door || segment.timeout))
            fail(where, "only interact and wait segments use an object, a door or a timeout");
        if (usesWait)
        {
            if (!segment.anchors.empty() || !segment.entries.empty())
                fail(where, "an interact or wait segment has no points or pulled units");
            if (segment.timeout && (segment.timeout < 5 || segment.timeout > 600))
                fail(where, "the timeout must be 0 (60 seconds) or 5-600 seconds");
            if (segment.kind == SegmentKind::Interact)
            {
                if (!segment.object)
                    fail(where, "an interact segment needs an object to use");
                if (segment.boss)
                    fail(where, "an interact segment has no boss");
                if (!HasSpots(segment))
                    fail(where, "an interact segment needs a tank spot and a party spot");
            }
            else
            {
                if (segment.object)
                    fail(where, "a wait segment uses no object (a door to open is `door`)");
                if (!segment.door && !segment.encounterData && !segment.boss)
                    fail(where, "a wait segment needs something to wait for: a door, instance data or a unit");
            }
            if (HasSpots(segment))
            {
                Point const zero;
                if (Distance(segment.tankSpot, zero) < 0.01f || Distance(segment.partySpot, zero) < 0.01f)
                    fail(where, "give both a tank spot and a party spot, or neither");
                else if (Distance2d(segment.tankSpot, segment.partySpot) > 40.0f)
                    fail(where, "the party spot is over 40 yards from the tank spot");
            }
        }
        else if (segment.kind == SegmentKind::Drop)
        {
            if (!segment.anchors.empty() || !segment.entries.empty() || segment.boss)
                fail(where, "a drop segment has no points, pulled units or boss");
            Point const zero;
            float const down = segment.tankSpot.z - segment.partySpot.z;
            if (Distance(segment.tankSpot, zero) < 0.01f || Distance(segment.partySpot, zero) < 0.01f)
                fail(where, "a drop segment needs a tank spot (the top) and a party spot (the landing)");
            else if (Distance2d(segment.tankSpot, segment.partySpot) > 15.0f)
                fail(where, "the landing is over 15 yards from the top of the drop");
            else if (down < 1.0f || down > 12.0f)
                fail(where, "the landing must be 1-12 yards below the top of the drop");
        }
        else if (segment.kind == SegmentKind::Path)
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
            if (segment.clear && segment.entries.empty())
                fail(where, "a path that must be cleared needs units to pull");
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

    std::map<std::pair<uint32_t, uint32_t>, std::vector<std::pair<uint32_t, std::string>>> claimed;  // routes and wings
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
        route.wing = row->wing;
        route.partial = row->partial;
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
            else if (segmentRow->kind == "interact")
                segment.kind = SegmentKind::Interact;
            else if (segmentRow->kind == "wait")
                segment.kind = SegmentKind::Wait;
            else if (segmentRow->kind == "drop")
                segment.kind = SegmentKind::Drop;
            else
                problems.push_back("segment " + std::to_string(number) + " has unknown kind '" + segmentRow->kind + "'");
            segment.corridor = segmentRow->corridor;
            segment.boss = segmentRow->boss;
            segment.tankSpot = segmentRow->tank;
            segment.partySpot = segmentRow->party;
            segment.pullRange = segmentRow->pullRange;
            segment.encounterData = segmentRow->encounterData;
            segment.minPull = segmentRow->minPull;
            segment.clear = segmentRow->clear;
            segment.hold = segmentRow->hold;
            segment.object = segmentRow->object;
            segment.door = segmentRow->door;
            segment.waitValue = segmentRow->waitValue;
            segment.timeout = segmentRow->timeout;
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
            // Several routes may share a map and difficulty only as named wings, each wing once.
            for (auto const& [other, wing] : claimed[{route.map, route.difficulty}])
                if (route.wing.empty() || wing.empty() || wing == route.wing)
                {
                    problems.push_back("map " + std::to_string(route.map) + " difficulty " + std::to_string(route.difficulty) +
                        " already has route " + std::to_string(other) + (route.wing.empty() || wing.empty() ? std::string(
                        " (routes sharing a map need wing names)") : " for wing '" + wing + "'"));
                    break;
                }
        }
        if (!problems.empty())
        {
            for (std::string const& problem : problems)
                out.problems.push_back(Describe(id, row->name) + ": " + problem);
            continue;
        }
        claimed[{route.map, route.difficulty}].push_back({id, route.wing});
        out.routes.push_back(std::move(route));
    }
    return out;
}

// The wings of a shared map are routes on the same map and difficulty: run the one with a route
// point or spot nearest to where the party stands (where the leader entered).
inline size_t ChooseWing(std::vector<Route const*> const& routes, Point const& at)
{
    size_t best = 0;
    float bestDistance = -1.0f;
    for (size_t i = 0; i < routes.size(); ++i)
        for (Segment const& segment : routes[i]->segments)
        {
            std::vector<Point> points = segment.anchors;
            if (HasSpots(segment))
            {
                points.push_back(segment.tankSpot);
                points.push_back(segment.partySpot);
            }
            for (Point const& p : points)
            {
                float const d = Distance(at, p);
                if (bestDistance < 0.0f || d < bestDistance)
                {
                    best = i;
                    bestDistance = d;
                }
            }
        }
    return best;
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
