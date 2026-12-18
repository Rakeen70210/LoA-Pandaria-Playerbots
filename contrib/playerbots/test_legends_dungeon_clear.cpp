// Policy test for Legends Dungeon Clear (modules/mod_legends_bots/src/DungeonClear/Planner.h).
// Also checks route assembly (Route.h) against the shipped route rows,
// modules/mod_legends_bots/data/sql/world/DungeonRoutes/install.sql.
// Build from the repository root:
//   g++ -std=c++17 -Wall -Wextra -Werror contrib/playerbots/test_legends_dungeon_clear.cpp -o /tmp/t && /tmp/t
#include "../../modules/mod_legends_bots/src/DungeonClear/Planner.h"
#include "../../modules/mod_legends_bots/src/DungeonClear/Route.h"

#include <cassert>
#include <cmath>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

using namespace LegendsBots::DungeonClear;
using namespace std::chrono_literals;

namespace
{
bool Near(float a, float b, float eps = 0.05f) { return std::fabs(a - b) <= eps; }

// Straight-line walks to route samples in pull range; the server adapter uses navmesh walks.
std::function<std::vector<Candidate>(Mob const&)> Straight(std::vector<Point> const& route, Point const& tank, Rules const& rules)
{
    return [route, tank, rules](Mob const& mob)
    {
        std::vector<std::pair<float, Candidate>> spots;
        for (size_t k = 0; k < route.size(); ++k)
        {
            float const range = Distance2d(route[k], mob.pos);
            if (range >= rules.minThrow + 0.5f && range <= rules.maxThrow - 0.5f)
            {
                Candidate candidate;
                candidate.key = uint32_t(k);
                candidate.spot = route[k];
                candidate.walk = Sample({tank, route[k]});
                spots.emplace_back(Distance2d(tank, route[k]), candidate);
            }
        }
        std::stable_sort(spots.begin(), spots.end(), [](auto const& a, auto const& b) { return a.first < b.first; });
        std::vector<Candidate> out;
        for (auto const& spot : spots)
            out.push_back(spot.second);
        return out;
    };
}

bool Clear(Point const&, Mob const&) { return true; }
}

// The rows of every `INSERT INTO `table` (`column`, ...) VALUES (...), (...);` in a SQL file, by column name.
// Enough SQL for the route rows: numbers and single-quoted strings with backslash escapes.
using Row = std::map<std::string, std::string>;
std::vector<Row> Rows(std::string const& sql, std::string const& table)
{
    std::vector<Row> rows;
    std::string const head = "INSERT INTO `" + table + "`";
    for (size_t at = sql.find(head); at != std::string::npos; at = sql.find(head, at + 1))
    {
        std::vector<std::string> columns;
        size_t const open = sql.find('(', at), values = sql.find("VALUES", at);
        assert(open < values && "route inserts name their columns");
        for (size_t c = sql.find('`', open); c < values; c = sql.find('`', sql.find('`', c + 1) + 1))
            columns.push_back(sql.substr(c + 1, sql.find('`', c + 1) - c - 1));
        size_t i = values + 6;
        while (i < sql.size() && sql[i] != ';')
        {
            if (sql[i] != '(')
            {
                ++i;
                continue;
            }
            std::vector<std::string> row;
            std::string field;
            bool quoted = false;
            for (++i; i < sql.size(); ++i)
            {
                char const c = sql[i];
                if (quoted)
                {
                    if (c == '\\')
                        field += sql[++i];
                    else if (c == '\'')
                        quoted = false;
                    else
                        field += c;
                }
                else if (c == '\'')
                    quoted = true;
                else if (c == ',' || c == ')')
                {
                    row.push_back(field);
                    field.clear();
                    if (c == ')')
                        break;
                }
                else if (c != ' ' && c != '\n')
                    field += c;
            }
            assert(row.size() == columns.size());
            Row named;
            for (size_t k = 0; k < row.size(); ++k)
                named[columns[k]] = row[k];
            rows.push_back(named);
            ++i;
        }
    }
    return rows;
}

uint32_t U(std::string const& s) { return uint32_t(std::stoul(s)); }
float F(std::string const& s) { return std::stof(s); }
// A column the insert leaves out has the table default.
std::string Get(Row const& row, std::string const& column, std::string const& fallback = "0")
{
    auto it = row.find(column);
    return it == row.end() ? fallback : it->second;
}

Assembly ShippedRoutes()
{
    std::ifstream file("modules/mod_legends_bots/data/sql/world/DungeonRoutes/install.sql");
    assert(file && "run from the repository root");
    std::string const sql{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    std::vector<RouteRow> routes;
    for (Row const& r : Rows(sql, "legends_dungeon_route"))
        routes.push_back({U(Get(r, "id")), U(Get(r, "map")), U(Get(r, "difficulty")), Get(r, "name"), U(Get(r, "min_level")),
            U(Get(r, "enabled", "1")) != 0, Get(r, "wing", ""), U(Get(r, "partial")) != 0});
    std::vector<SegmentRow> segments;
    for (Row const& r : Rows(sql, "legends_dungeon_segment"))
        segments.push_back({U(Get(r, "route")), U(Get(r, "segment")), Get(r, "name"), Get(r, "kind"), F(Get(r, "corridor")),
            U(Get(r, "boss")), {F(Get(r, "tank_x")), F(Get(r, "tank_y")), F(Get(r, "tank_z"))},
            {F(Get(r, "party_x")), F(Get(r, "party_y")), F(Get(r, "party_z"))}, F(Get(r, "pull_range")),
            U(Get(r, "encounter_data")), F(Get(r, "min_pull")), U(Get(r, "object")), U(Get(r, "door")),
            U(Get(r, "wait_value", "3")), U(Get(r, "timeout")), U(Get(r, "clear")) != 0, U(Get(r, "hold")) != 0});
    std::vector<PointRow> points;
    for (Row const& r : Rows(sql, "legends_dungeon_point"))
        points.push_back({U(Get(r, "route")), U(Get(r, "segment")), U(Get(r, "point")), {F(Get(r, "x")), F(Get(r, "y")), F(Get(r, "z"))}});
    std::vector<UnitRow> units;
    for (Row const& r : Rows(sql, "legends_dungeon_unit"))
        units.push_back({U(Get(r, "route")), U(Get(r, "segment")), U(Get(r, "entry")), Get(r, "role")});
    return Assemble(routes, segments, points, units);
}

bool Mentions(std::vector<std::string> const& problems, std::string const& text)
{
    for (std::string const& problem : problems)
        if (problem.find(text) != std::string::npos)
            return true;
    return false;
}

// Interact and wait segments: what each needs, and what they report while waiting.
template <typename One>
void TestInteractAndWait(One const& one, RouteRow const& bad, std::vector<SegmentRow> const& twoRoutes, std::vector<PointRow> const& twoLines)
{
    SegmentRow lever{9, 1, "the lever", "interact", 0.0f, 0, {5, 0, 0}, {15, 0, 0}, 0.0f, 0, 0.0f, 186609, 0, 3, 0};
    SegmentRow gate{9, 2, "the gate", "wait", 0.0f, 0, {}, {}, 0.0f, 0, 0.0f, 0, 186694, 3, 20};
    std::vector<SegmentRow> rows = twoRoutes;
    rows.push_back(lever);
    rows.push_back(gate);
    Assembly a = one(bad, rows, twoLines, {});
    assert(a.problems.empty() && a.routes.size() == 2);
    Route const& route = a.routes[1];
    assert(route.segments[1].kind == SegmentKind::Interact && route.segments[1].object == 186609 && HasSpots(route.segments[1]));
    assert(route.segments[2].kind == SegmentKind::Wait && route.segments[2].door == 186694 && !HasSpots(route.segments[2]));
    assert(TimeoutSeconds(route.segments[1]) == 60 && TimeoutSeconds(route.segments[2]) == 20);
    assert(!CompletesDungeon(route));

    // A route whose last boss is followed only by interact and wait segments (an exit door) still completes the dungeon.
    std::vector<SegmentRow> withExit = twoRoutes;
    withExit.push_back({9, 1, "Boss", "boss", 0.0f, 100, {5, 0, 0}, {15, 0, 0}, 29.0f, 1});
    withExit.push_back({9, 2, "the exit", "wait", 0.0f, 0, {}, {}, 0.0f, 0, 0.0f, 0, 186694, 3, 0});
    a = one(bad, withExit, twoLines, {});
    assert(a.problems.empty() && CompletesDungeon(a.routes[1]));

    auto const refused = [&](SegmentRow segment, std::string const& why)
    {
        std::vector<SegmentRow> broken = twoRoutes;
        segment.segment = 1;
        broken.push_back(segment);
        Assembly b = one(bad, broken, twoLines, {});
        return b.routes.size() == 1 && Mentions(b.problems, why);
    };
    SegmentRow noObject = lever;
    noObject.object = 0;
    assert(refused(noObject, "an interact segment needs an object to use"));
    SegmentRow noSpots = lever;
    noSpots.tank = {};
    noSpots.party = {};
    assert(refused(noSpots, "an interact segment needs a tank spot and a party spot"));
    SegmentRow halfSpots = gate;
    halfSpots.tank = {5, 0, 0};
    assert(refused(halfSpots, "give both a tank spot and a party spot, or neither"));
    SegmentRow farParty = lever;
    farParty.party = {80, 0, 0};
    assert(refused(farParty, "the party spot is over 40 yards from the tank spot"));
    SegmentRow nothing = gate;
    nothing.door = 0;
    assert(refused(nothing, "a wait segment needs something to wait for"));
    SegmentRow waitUses = gate;
    waitUses.object = 5;
    assert(refused(waitUses, "a wait segment uses no object"));
    SegmentRow slow = gate;
    slow.timeout = 3;
    assert(refused(slow, "the timeout must be 0 (60 seconds) or 5-600 seconds"));
    SegmentRow pathDoor{9, 1, "hall2", "path", 20.0f, 0, {}, {}, 0.0f, 0, 0.0f, 0, 186694, 3, 0};
    std::vector<SegmentRow> broken = twoRoutes;
    broken.push_back(pathDoor);
    std::vector<PointRow> morePoints = twoLines;
    morePoints.push_back({9, 1, 0, {30, 0, 0}});
    morePoints.push_back({9, 1, 1, {60, 0, 0}});
    a = one(bad, broken, morePoints, {});
    assert(a.routes.size() == 1 && Mentions(a.problems, "only interact and wait segments use an object, a door or a timeout"));
    std::vector<PointRow> leverPoints = twoLines;
    leverPoints.push_back({9, 1, 0, {30, 0, 0}});
    rows = twoRoutes;
    rows.push_back(lever);
    a = one(bad, rows, leverPoints, {});
    assert(a.routes.size() == 1 && Mentions(a.problems, "an interact or wait segment has no points or pulled units"));

    // What they wait for.
    Segment wait;
    wait.kind = SegmentKind::Wait;
    wait.door = 186694;
    wait.encounterData = 7;
    Observed seen;
    seen.doorName = "Giant Portcullis";
    assert(Pending(wait, seen) == "Giant Portcullis to open and instance data 7 to read 3 (now 0)");
    seen.doorOpen = true;
    seen.data = 3;
    assert(Pending(wait, seen).empty());
    wait = Segment{};
    wait.kind = SegmentKind::Wait;
    wait.boss = 26668;
    seen = Observed{};
    seen.unitName = "Svala Sorrowgrave";
    assert(Pending(wait, seen) == "Svala Sorrowgrave to become attackable");
    seen.unitReady = true;
    assert(Pending(wait, seen).empty());
    Segment use;
    use.kind = SegmentKind::Interact;
    use.object = 186609;
    seen = Observed{};
    seen.objectName = "Glowing Anvil";
    assert(Pending(use, seen) == "Glowing Anvil to change");
    seen.objectChanged = true;
    assert(Pending(use, seen).empty());
    use.door = 186694;  // with a door of its own, the door decides, not the object
    seen.objectChanged = false;
    seen.doorOpen = true;
    assert(Pending(use, seen).empty());
}

// The wings of a shared map: named routes on one map and difficulty; the nearest wing runs.
// Drop: the party steps off a ledge the navmesh does not join to the landing below (Wailing Caverns, Serpentis's ramp).
template <typename One>
void TestDrop(One const& one, RouteRow const& bad, std::vector<SegmentRow> const& twoRoutes, std::vector<PointRow> const& twoLines)
{
    SegmentRow ledge{9, 1, "the drop", "drop", 0.0f, 0, {-294.5f, 0.7f, -57.1f}, {-285.0f, 4.5f, -64.0f}};
    std::vector<SegmentRow> rows = twoRoutes;
    rows.push_back(ledge);
    Assembly a = one(bad, rows, twoLines, {});
    assert(a.problems.empty() && a.routes.size() == 2);
    Segment const& drop = a.routes[1].segments[1];
    assert(drop.kind == SegmentKind::Drop && HasSpots(drop) && !CompletesDungeon(a.routes[1]));

    // A boss route that ends with a drop has not finished its last boss's section of the dungeon.
    std::vector<SegmentRow> withBoss = twoRoutes;
    withBoss.push_back({9, 1, "Boss", "boss", 0.0f, 100, {5, 0, 0}, {15, 0, 0}, 29.0f, 1});
    SegmentRow after = ledge;
    after.segment = 2;
    withBoss.push_back(after);
    a = one(bad, withBoss, twoLines, {});
    assert(a.problems.empty() && !CompletesDungeon(a.routes[1]));

    // A partial route (Wailing Caverns to Verdan; Mutanus needs the escort) ends "finished" even after a boss.
    std::vector<SegmentRow> bossLast = twoRoutes;
    bossLast.push_back({9, 1, "Boss", "boss", 0.0f, 100, {5, 0, 0}, {15, 0, 0}, 29.0f, 1});
    a = one(bad, bossLast, twoLines, {});
    assert(a.problems.empty() && CompletesDungeon(a.routes[1]));
    RouteRow partial = bad;
    partial.partial = true;
    a = one(partial, bossLast, twoLines, {});
    assert(a.problems.empty() && a.routes[1].partial && !CompletesDungeon(a.routes[1]));

    auto const refused = [&](SegmentRow segment, std::string const& why)
    {
        std::vector<SegmentRow> broken = twoRoutes;
        broken.push_back(segment);
        Assembly b = one(bad, broken, twoLines, {});
        return b.routes.size() == 1 && Mentions(b.problems, why);
    };
    SegmentRow noLanding = ledge;
    noLanding.party = {};
    assert(refused(noLanding, "a drop segment needs a tank spot (the top) and a party spot (the landing)"));
    SegmentRow far = ledge;
    far.party = {-270.0f, 4.5f, -64.0f};
    assert(refused(far, "the landing is over 15 yards from the top of the drop"));
    SegmentRow up = ledge;
    up.party.z = -50.0f;
    assert(refused(up, "the landing must be 1-12 yards below the top of the drop"));
    SegmentRow deep = ledge;
    deep.party.z = -80.0f;
    assert(refused(deep, "the landing must be 1-12 yards below the top of the drop"));
    SegmentRow withBossEntry = ledge;
    withBossEntry.boss = 100;
    assert(refused(withBossEntry, "a drop segment has no points, pulled units or boss"));
    // Only a path that pulls something can be one that must be cleared.
    SegmentRow clearDrop = ledge;
    clearDrop.clear = true;
    assert(refused(clearDrop, "only a path segment can be one that must be cleared"));
    // Only a path can hold its ground (a section marked `hold`).
    SegmentRow holdDrop = ledge;
    holdDrop.hold = true;
    assert(refused(holdDrop, "only a path segment can hold its ground"));
    SegmentRow withDoor = ledge;
    withDoor.door = 186694;
    assert(refused(withDoor, "only interact and wait segments use an object, a door or a timeout"));
    std::vector<PointRow> dropPoints = twoLines;
    dropPoints.push_back({9, 1, 0, {30, 0, 0}});
    dropPoints.push_back({9, 1, 1, {60, 0, 0}});
    a = one(bad, rows, dropPoints, {});
    assert(a.routes.size() == 1 && Mentions(a.problems, "a drop segment has no points, pulled units or boss"));
}

void TestWings(RouteRow const& good, SegmentRow const& path, std::vector<PointRow> const& line)
{
    RouteRow east = good, west = good;
    east.id = 20;
    east.name = "Maze (East)";
    east.wing = "east";
    west.id = 21;
    west.name = "Maze (West)";
    west.wing = "west";
    SegmentRow eastPath = path, westPath = path;
    eastPath.route = 20;
    westPath.route = 21;
    std::vector<PointRow> points;
    for (PointRow p : line)
    {
        p.route = 20;
        points.push_back(p);
        p.route = 21;
        p.at.x = -p.at.x;
        points.push_back(p);
    }
    Assembly a = Assemble({east, west}, {eastPath, westPath}, points, {});
    assert(a.problems.empty() && a.routes.size() == 2);
    std::vector<Route const*> wings{&a.routes[0], &a.routes[1]};
    assert(ChooseWing(wings, {45, 2, 0}) == 0 && ChooseWing(wings, {-40, 0, 0}) == 1);

    // A second route on a map needs wing names on both, each wing once.
    RouteRow unnamed = west;
    unnamed.wing.clear();
    a = Assemble({east, unnamed}, {eastPath, westPath}, points, {});
    assert(a.routes.size() == 1 && Mentions(a.problems, "routes sharing a map need wing names"));
    RouteRow twice = west;
    twice.wing = "east";
    a = Assemble({east, twice}, {eastPath, westPath}, points, {});
    assert(a.routes.size() == 1 && Mentions(a.problems, "already has route 20 for wing 'east'"));
}

void TestRouteRows()
{
    // The shipped rows: seven clean routes, the whole of Utgarde Keep (Normal) and of Ragefire Chasm
    // (Normal), Blackfathom Deeps (Normal) to Aku'mai, and the whole Deadmines (Normal), Shadowfang Keep (Normal),
    // Stormwind Stockade (Normal) and Gnomeregan (Normal), as accepted on staging.
    Assembly const shipped = ShippedRoutes();
    assert(shipped.problems.empty() && shipped.disabled.empty() && shipped.routes.size() == 7);
    Route const& uk = shipped.routes.front();
    assert(uk.id == 1 && uk.map == 574 && uk.difficulty == 1 && uk.minLevel == 68 && uk.segments.size() == 17);
    assert(uk.name == "Utgarde Keep (Normal)" && CompletesDungeon(uk));
    assert(uk.segments[0].anchors.size() == 3 && uk.segments[1].anchors.size() == 10 && uk.segments[2].anchors.size() == 24);
    assert(uk.segments[0].anchors[0].x == 157.878f && uk.segments[0].anchors[0].y == -84.7025f && uk.segments[0].corridor == 32.0f);
    assert((uk.segments[0].entries == std::vector<uint32_t>{23961, 24078, 24079, 24080, 24137}));
    assert((uk.segments[2].avoid == std::vector<uint32_t>{23953}) && uk.segments[2].entries.size() == 8);
    Segment const& keleseth = uk.segments[3];
    assert(keleseth.kind == SegmentKind::Boss && keleseth.boss == 23953 && keleseth.encounterData == 2 &&
        keleseth.tankSpot.x == 222.0f && keleseth.partySpot.y == 208.9f && keleseth.pullRange == 29.0f);
    assert(uk.segments[4].name == "Prince Keleseth's room" && uk.segments[4].anchors.size() == 3);
    Segment const& twins = uk.segments[10];
    assert(twins.kind == SegmentKind::Boss && twins.boss == 24200 && twins.encounterData == 5);
    Segment const& ingvar = uk.segments[16];
    assert(ingvar.kind == SegmentKind::Boss && ingvar.boss == 23954 && ingvar.encounterData == 7);
    for (Segment const& segment : uk.segments)
        assert(segment.minPull == 0.0f);
    Route const& rfc = shipped.routes[1];
    assert(rfc.id == 2 && rfc.map == 389 && rfc.difficulty == 1 && rfc.minLevel == 15 && rfc.segments.size() == 9);
    assert(rfc.name == "Ragefire Chasm (Normal)" && CompletesDungeon(rfc));
    std::vector<uint32_t> bosses;
    for (Segment const& segment : rfc.segments)
        if (segment.kind == SegmentKind::Boss)
        {
            bosses.push_back(segment.boss);
            assert(segment.encounterData == 0);  // this instance script keeps no boss data: the boss's death counts
        }
    assert((bosses == std::vector<uint32_t>{61408, 61412, 61463, 61528}));
    Route const& bfd = shipped.routes[2];
    assert(bfd.id == 3 && bfd.map == 48 && bfd.difficulty == 1 && bfd.minLevel == 20 && bfd.segments.size() == 13);
    assert(bfd.name == "Blackfathom Deeps (Normal)" && CompletesDungeon(bfd));
    assert(bfd.segments[0].minPull == 8.0f);
    bosses.clear();
    for (Segment const& segment : bfd.segments)
        if (segment.kind == SegmentKind::Boss)
        {
            bosses.push_back(segment.boss);
            assert(segment.encounterData == 0);  // Kelris included: the script did not store his state
        }
    assert((bosses == std::vector<uint32_t>{4887, 6243, 4832, 4829}));
    for (uint32_t k = 0; k < 4; ++k)
        assert(bfd.segments[6 + k].kind == SegmentKind::Interact && bfd.segments[6 + k].object == 21118 + k);
    Segment const& portal = bfd.segments[10];
    assert(portal.kind == SegmentKind::Wait && portal.door == 21117 && portal.timeout == 180);
    assert(bfd.segments[12].pullRange == 35.0f);
    // The Deadmines: the Defias Watchers must be cleared before Foe Reaper 5000, the tank holds its ground in Ironclad
    // Cove only, and the Defias Cannon is an interact segment.
    Route const& dm = shipped.routes[3];
    assert(dm.id == 5 && dm.map == 36 && dm.difficulty == 1 && dm.minLevel == 18 && dm.segments.size() == 17);
    assert(dm.name == "Deadmines (Normal)" && CompletesDungeon(dm));
    for (size_t k = 0; k < dm.segments.size(); ++k)
    {
        assert(dm.segments[k].clear == (k == 9));
        assert(dm.segments[k].hold == (k == 14));
    }
    assert(dm.segments[9].name == "the Defias Watchers on the foundry floor" && dm.segments[14].name == "Ironclad Cove to the Admiral's deck");
    assert(dm.segments[13].kind == SegmentKind::Interact && dm.segments[13].object == 16398);
    bosses.clear();
    for (Segment const& segment : dm.segments)
        if (segment.kind == SegmentKind::Boss)
            bosses.push_back(segment.boss);
    assert((bosses == std::vector<uint32_t>{47162, 47297, 43778, 47626, 47739}));
    // Shadowfang Keep: Baron Silverlaine's dining hall must be cleared, with the tank holding its ground, before
    // Silverlaine, whose party spot is in the cleared hall; the bosses are fought by their death (no instance data).
    Route const& sfk = shipped.routes[4];
    assert(sfk.id == 6 && sfk.map == 33 && sfk.difficulty == 1 && sfk.minLevel == 23 && sfk.segments.size() == 14);
    assert(sfk.name == "Shadowfang Keep (Normal)" && CompletesDungeon(sfk));
    for (size_t k = 0; k < sfk.segments.size(); ++k)
    {
        assert(sfk.segments[k].clear == (k == 4));
        assert(sfk.segments[k].hold == (k == 4));
    }
    Segment const& hall = sfk.segments[4];
    assert(hall.name == "Baron Silverlaine's dining hall" && hall.corridor == 30.0f);
    assert((hall.entries == std::vector<uint32_t>{3875, 47231}) && (hall.avoid == std::vector<uint32_t>{3887}));
    assert(sfk.segments[5].boss == 3887 && Distance(hall.anchors.back(), sfk.segments[5].partySpot) < 0.01f);
    bosses.clear();
    for (Segment const& segment : sfk.segments)
        if (segment.kind == SegmentKind::Boss)
        {
            bosses.push_back(segment.boss);
            assert(segment.encounterData == 0);
        }
    assert((bosses == std::vector<uint32_t>{46962, 3887, 4278, 46963, 46964}));
    // The Stockade: the north cells and Hogger's room must be cleared before Hogger; Hogger, Lord Overheat and Randolph
    // Moloch are fought by the boss's death (no instance data).
    Route const& stocks = shipped.routes[5];
    assert(stocks.id == 7 && stocks.map == 34 && stocks.difficulty == 1 && stocks.minLevel == 27 && stocks.segments.size() == 8);
    assert(stocks.name == "Stormwind Stockade (Normal)" && CompletesDungeon(stocks));
    assert(!stocks.segments[0].clear && stocks.segments[1].clear && stocks.segments[2].clear && stocks.segments[2].name == "Hogger's room");
    assert(stocks.segments[2].avoid.empty() && stocks.segments[2].corridor == 30.0f);
    bosses.clear();
    for (Segment const& segment : stocks.segments)
        if (segment.kind == SegmentKind::Boss)
        {
            bosses.push_back(segment.boss);
            assert(segment.encounterData == 0);
        }
    assert((bosses == std::vector<uint32_t>{46254, 46264, 46383}));
    // Gnomeregan: four bosses fought by their death (the instance script keeps no boss data), and the tank opens the
    // Final Chamber door (a quick-open lock any player clicks) before Mekgineer Thermaplugg. Grubbis is not on it.
    Route const& gnomeregan = shipped.routes[6];
    assert(gnomeregan.id == 8 && gnomeregan.map == 90 && gnomeregan.difficulty == 1 && gnomeregan.minLevel == 28 &&
        gnomeregan.segments.size() == 14);
    assert(gnomeregan.name == "Gnomeregan (Normal)" && CompletesDungeon(gnomeregan));
    Segment const& finalChamber = gnomeregan.segments[12];
    assert(finalChamber.kind == SegmentKind::Interact && finalChamber.object == 142207 && finalChamber.door == 142207 &&
        finalChamber.timeout == 40);
    bosses.clear();
    for (Segment const& segment : gnomeregan.segments)
    {
        assert(!segment.clear && !segment.hold && segment.minPull == 0.0f);
        if (segment.kind == SegmentKind::Boss)
        {
            bosses.push_back(segment.boss);
            assert(segment.encounterData == 0);
        }
    }
    assert((bosses == std::vector<uint32_t>{7079, 6235, 6229, 7800}));
    assert(Defeated(keleseth.name) == "Prince Keleseth is defeated.");
    assert(Defeated(twins.name) == "Skarvald the Constructor and Dalronn the Controller are defeated.");

    // A route that stops before its last boss only finishes; one ending with a boss completes the dungeon.
    Route partial = uk;
    partial.segments.resize(5);
    assert(!CompletesDungeon(partial) && !CompletesDungeon(Route{}));

    // Each kind of broken row refuses its whole route with a reason; good routes still load.
    RouteRow const good{7, 33, 1, "Good", 15, true, ""};
    SegmentRow const path{7, 0, "hall", "path", 20.0f, 0, {}, {}, 0.0f, 0};
    std::vector<PointRow> const line{{7, 0, 0, {0, 0, 0}}, {7, 0, 1, {50, 0, 0}}};
    auto const one = [&](RouteRow route, std::vector<SegmentRow> segments, std::vector<PointRow> points, std::vector<UnitRow> units)
    {
        Assembly a = Assemble({route, good}, segments, points, units);
        return a;
    };
    std::vector<SegmentRow> const twoRoutes{path, {9, 0, "hall", "path", 20.0f, 0, {}, {}, 0.0f, 0}};
    std::vector<PointRow> twoLines = line;
    twoLines.push_back({9, 0, 0, {0, 0, 0}});
    twoLines.push_back({9, 0, 1, {30, 0, 0}});
    RouteRow bad{9, 34, 1, "Bad", 20, true, ""};

    Assembly a = one(bad, twoRoutes, twoLines, {});
    assert(a.routes.size() == 2 && a.problems.empty());

    a = one(bad, twoRoutes, twoLines, {{9, 0, 100, "pull"}, {9, 0, 100, "avoid"}});
    assert(a.routes.size() == 1 && a.routes[0].id == 7 && Mentions(a.problems, "route 9 (Bad): segment 0 (hall): unit 100 is both pulled and avoided"));

    a = one(bad, twoRoutes, twoLines, {{9, 0, 100, "guard"}});
    assert(a.routes.size() == 1 && Mentions(a.problems, "unknown role 'guard'"));

    std::vector<SegmentRow> closePull = twoRoutes;
    closePull[1].minPull = 5.0f;
    a = one(bad, closePull, twoLines, {});
    assert(a.routes.size() == 1 && Mentions(a.problems, "the closest pull distance must be 0 (default) or 8-19 yards"));
    closePull[1].minPull = 13.0f;
    a = one(bad, closePull, twoLines, {});
    assert(a.routes.size() == 2 && a.routes[1].segments[0].minPull == 13.0f);

    std::vector<SegmentRow> withBoss = twoRoutes;
    withBoss.push_back({9, 1, "Boss", "boss", 0.0f, 100, {5, 0, 0}, {15, 0, 0}, 29.0f, 1});
    a = one(bad, withBoss, twoLines, {{9, 0, 100, "pull"}});
    assert(a.routes.size() == 1 && Mentions(a.problems, "unit 100 is a boss of this route"));
    a = one(bad, withBoss, twoLines, {{9, 0, 101, "pull"}, {9, 1, 100, "avoid"}});
    assert(a.routes.size() == 2 && a.routes[1].id == 9 && a.routes[1].segments[1].kind == SegmentKind::Boss);

    std::vector<SegmentRow> gap = twoRoutes;
    gap.push_back({9, 2, "late", "path", 20.0f, 0, {}, {}, 0.0f, 0});
    a = one(bad, gap, twoLines, {});
    assert(a.routes.size() == 1 && Mentions(a.problems, "without gaps"));

    std::vector<SegmentRow> wrongKind = twoRoutes;
    wrongKind[1].kind = "door";
    a = one(bad, wrongKind, twoLines, {});
    assert(a.routes.size() == 1 && Mentions(a.problems, "unknown kind 'door'"));

    std::vector<PointRow> shortLine = line;
    shortLine.push_back({9, 0, 0, {0, 0, 0}});
    a = one(bad, twoRoutes, shortLine, {});
    assert(a.routes.size() == 1 && Mentions(a.problems, "a path needs at least two points"));

    std::vector<PointRow> farLine = line;
    farLine.push_back({9, 0, 0, {0, 0, 0}});
    farLine.push_back({9, 0, 1, {500, 0, 0}});
    a = one(bad, twoRoutes, farLine, {});
    assert(a.routes.size() == 1 && Mentions(a.problems, "over 400 yards apart"));

    std::vector<SegmentRow> wide = twoRoutes;
    wide[1].corridor = 90.0f;
    a = one(bad, wide, twoLines, {});
    assert(a.routes.size() == 1 && Mentions(a.problems, "corridor must be 5-60 yards"));

    std::vector<SegmentRow> spotless = twoRoutes;
    spotless.push_back({9, 1, "Boss", "boss", 0.0f, 100, {}, {}, 29.0f, 1});
    a = one(bad, spotless, twoLines, {});
    assert(a.routes.size() == 1 && Mentions(a.problems, "needs a tank spot and a party spot"));

    RouteRow sameMap = bad;
    sameMap.map = 33;
    a = one(sameMap, twoRoutes, twoLines, {});
    assert(a.routes.size() == 1 && a.routes[0].id == 7 && Mentions(a.problems, "already has route 7"));

    RouteRow off = bad;
    off.enabled = false;
    a = one(off, twoRoutes, twoLines, {});
    assert(a.routes.size() == 1 && a.disabled == std::vector<uint32_t>{9} && a.problems.empty());

    RouteRow young = bad;
    young.minLevel = 0;
    a = one(young, twoRoutes, twoLines, {});
    assert(a.routes.size() == 1 && Mentions(a.problems, "minimum level must be 1-90"));

    a = one(bad, twoRoutes, twoLines, {{12, 0, 5, "pull"}});
    assert(a.routes.size() == 2 && Mentions(a.problems, "legends_dungeon_unit rows refer to missing route 12"));

    a = one(bad, {path}, line, {});
    assert(a.routes.size() == 1 && Mentions(a.problems, "route 9 (Bad): has no segments"));

    TestInteractAndWait(one, bad, twoRoutes, twoLines);
    TestDrop(one, bad, twoRoutes, twoLines);
    TestWings(good, path, line);

    // LegendsBots.DungeonClear.Routes
    RouteFilter filter = ParseRouteFilter("574:1, 36:1 bogus 1:x");
    assert(!filter.all && filter.Allows(574, 1) && filter.Allows(36, 1) && !filter.Allows(574, 2) && filter.problems.size() == 2);
    assert(ParseRouteFilter("*").Allows(1, 2) && ParseRouteFilter("").pairs.empty() && !ParseRouteFilter("").Allows(574, 1));
}

int main()
{
    TestRouteRows();

    // Geometry helpers.
    std::vector<Point> const line{{0, 0, 0}, {10, 0, 0}};
    std::vector<Point> const samples = Sample(line, 1.0f);
    assert(samples.size() == 11 && Near(samples[5].x, 5.0f) && Near(samples.back().x, 10.0f));
    assert(Near(Length(line), 10.0f));
    assert(Near(Along(line, 4.0f).x, 4.0f) && Near(Along(line, 40.0f).x, 10.0f) && Near(Along(line, -1.0f).x, 0.0f));
    assert(Nearest(samples, {6.2f, 3.0f, 0.0f}) == 6);

    // Utgarde Keep (Normal) entrance section, from the staging world data.
    Assembly const shipped = ShippedRoutes();
    Segment const& entrance = shipped.routes.front().segments.front();
    std::vector<Point> const route = Sample(entrance.anchors);
    Point const tank{157.878f, -84.7025f, 12.5537f};
    Rules rules;
    rules.corridor = entrance.corridor;

    Mob marrah{1, {183.9f, -76.2f, 15.9f}, true, false};
    Mob ironhelmA{2, {213.9f, -71.0f, 24.7f}, true, false};
    Mob ironhelmB{3, {211.3f, -63.2f, 24.7f}, true, false};
    Mob forgeMaster{4, {259.6f, -68.9f, 24.7f}, true, false};
    std::vector<Mob> mobs{forgeMaster, ironhelmB, ironhelmA, marrah};

    // Route order, and the two guards 8 yards apart are one pack.
    std::vector<size_t> const order = Targets(mobs, route, rules);
    assert(order.size() == 4 && mobs[order[0]].id == 1 && mobs[order[3]].id == 4);
    std::vector<size_t> const guards = PackOf(mobs, 2, rules);
    assert(guards.size() == 2);

    // Marrah first, from the entrance itself (27.4 yards); the party stays with the tank.
    std::optional<Plan> plan = Choose(mobs, route, rules, Straight(route, tank, rules), Clear, {});
    assert(plan && plan->target == 1 && plan->pack.size() == 1 && !plan->joined);
    assert(Distance2d(plan->pull.spot, marrah.pos) <= rules.maxThrow && Distance2d(plan->party, tank) < 1.0f);
    // Allowing joined pulls changes nothing while a pack can be pulled on its own.
    {
        Rules joining = rules;
        joining.joinPacks = true;
        std::optional<Plan> same = Choose(mobs, route, joining, Straight(route, tank, rules), Clear, {});
        assert(same && same->target == plan->target && same->pack == plan->pack && !same->joined &&
            same->pull.key == plan->pull.key);
    }

    // A rejected spot is not offered again.
    Rejected rejected{{1, plan->pull.key}};
    std::optional<Plan> other = Choose(mobs, route, rules, Straight(route, tank, rules), Clear, rejected);
    assert(other && other->target == 1 && other->pull.key != plan->pull.key);

    // With Marrah dead the guard pair is next, pulled together from at least 19 yards.
    mobs.pop_back();
    plan = Choose(mobs, route, rules, Straight(route, tank, rules), Clear, {});
    assert(plan && (plan->target == 2 || plan->target == 3) && plan->pack.size() == 2);
    for (Point const& q : plan->pull.walk)
        assert(Distance2d(q, ironhelmA.pos) >= rules.minThrow - 0.01f && Distance2d(q, ironhelmB.pos) >= rules.minThrow - 0.01f);
    assert(Length(plan->pull.walk) > rules.partyBack && Near(Distance(plan->party, plan->pull.spot), rules.partyBack, 0.6f));

    // No line of sight anywhere: nothing is planned and every target is reported.
    std::vector<uint64_t> unplannable;
    assert(!Choose(mobs, route, rules, Straight(route, tank, rules), [](Point const&, Mob const&) { return false; }, {}, &unplannable));
    assert(unplannable.size() == 3);

    // A unit that must never be pulled guards its whole pack...
    std::vector<Mob> guarded{ironhelmA, ironhelmB, {9, {205.0f, -56.0f, 24.7f}, false, true}};
    unplannable.clear();
    assert(!Choose(guarded, route, rules, Straight(route, tank, rules), Clear, {}, &unplannable));
    assert(unplannable.size() == 2);
    // ...and the walk keeps a wider berth from it than from ordinary units.
    // (31 yards from every reachable spot: fine for an ordinary unit, too close for a boss.)
    std::vector<Mob> boss{{20, {60.0f, 0.0f, 0.0f}, true, false}, {21, {40.0f, 30.0f, 0.0f}, false, false}};
    std::vector<Point> const corridor = Sample({{0, 0, 0}, {80, 0, 0}});
    Rules wide;
    plan = Choose(boss, corridor, wide, Straight(corridor, {0, 0, 0}, wide), Clear, {});
    assert(plan && plan->target == 20);
    boss[1].avoid = true;
    assert(!Choose(boss, corridor, wide, Straight(corridor, {0, 0, 0}, wide), Clear, {}));
    boss[1].pos.y = 38.0f;
    plan = Choose(boss, corridor, wide, Straight(corridor, {0, 0, 0}, wide), Clear, {});
    assert(plan && plan->target == 20);
    for (Point const& q : plan->pull.walk)
        assert(Distance2d(q, boss[1].pos) >= wide.avoidIsolation - 0.01f);

    // An ordinary unit near the walk blocks spots that would pass it.
    std::vector<Mob> blocked{{30, {60.0f, 0.0f, 0.0f}, true, false}, {31, {20.0f, 10.0f, 0.0f}, false, false}};
    assert(!Choose(blocked, corridor, wide, Straight(corridor, {0, 0, 0}, wide), Clear, {}));
    // A unit on another floor does not.
    blocked[1].pos.z = 20.0f;
    assert(Choose(blocked, corridor, wide, Straight(corridor, {0, 0, 0}, wide), Clear, {}));
    // A tank already inside a margin may stay there but not walk any closer.
    Candidate inside{0, {38.0f, 0.0f, 0.0f}, Sample({{10, 0, 0}, {38, 0, 0}})};
    std::vector<Mob> margin{{40, {60.0f, 0.0f, 0.0f}, true, false}, {41, {10.0f, 15.0f, 0.0f}, false, false}};
    assert(Isolated(inside, margin, 0, {0}, wide));
    assert(IsolationProblem(inside, margin, 0, {0}, wide).empty());
    inside.walk = Sample({{10, 0, 0}, {10, 5, 0}, {38, 0, 0}});
    assert(!Isolated(inside, margin, 0, {0}, wide));
    assert(IsolationProblem(inside, margin, 0, {0}, wide).rfind("walk passes unit 1 at ", 0) == 0);
    // Out of pull range.
    inside.walk = Sample({{10, 0, 0}, {30, 0, 0}});
    inside.spot = {30, 0, 0};
    assert(!Isolated(inside, margin, 0, {0}, wide));
    assert(IsolationProblem(inside, margin, 0, {0}, wide) == "range 30 yd");
    // Outside the corridor: not a target at all.
    std::vector<Mob> far{{50, {40.0f, 40.0f, 0.0f}, true, false}};
    assert(Targets(far, corridor, wide).empty());

    // A unit in deep water is planned from the surface above it (Blackfathom Deeps: a Murkshallow Snapclaw on a
    // pool floor 9 yards down swims up to the tank once pulled). Shallow units keep their own height.
    Mob pool{60, {60.0f, 0.0f, -9.0f}, true, false};
    PlanFromSurface(pool, 0.0f);
    assert(Near(pool.depth, 9.0f) && Near(pool.pos.z, 0.0f) && Near(Body(pool).z, -9.0f));
    Mob shallow{61, {0.0f, 0.0f, -2.0f}, true, false};
    PlanFromSurface(shallow, 0.0f);
    assert(shallow.depth == 0.0f && Near(shallow.pos.z, -2.0f));
    // On its own floor, 9 yards below the route, it is no target; from the surface it is, and gets a spot in reach.
    std::vector<Mob> deep{{62, {60.0f, 10.0f, -9.0f}, true, false}};
    assert(Targets(deep, corridor, wide).empty());
    PlanFromSurface(deep[0], 0.0f);
    assert(Targets(deep, corridor, wide).size() == 1);
    plan = Choose(deep, corridor, wide, Straight(corridor, {0, 0, 0}, wide), Clear, {});
    assert(plan && plan->target == 62 && Reach(plan->pull.spot, deep[0]) <= wide.maxThrow);
    assert(Distance2d(plan->pull.spot, deep[0].pos) < wide.maxThrow - 1.0f);
    // The reach of a pull counts the depth: 26 yards across and 14 down is out of range.
    Candidate across{0, {26.0f, 0.0f, 0.0f}, Sample({{0, 0, 0}, {26, 0, 0}})};
    std::vector<Mob> deeper{{63, {52.0f, 0.0f, -14.0f}, true, false}};
    PlanFromSurface(deeper[0], 0.0f);
    assert(!Isolated(across, deeper, 0, {0}, wide) && IsolationProblem(across, deeper, 0, {0}, wide) == "range 30 yd");
    // So does the berth a walk keeps from an underwater unit it does not pull: 23 yards across and 9 down (24.7) is
    // clear of the 24-yard margin, 21 across (22.8) is not.
    std::vector<Mob> under{{64, {80.0f, 0.0f, 0.0f}, true, false}, {65, {45.0f, 23.0f, -9.0f}, false, false}};
    PlanFromSurface(under[1], 0.0f);
    plan = Choose(under, corridor, wide, Straight(corridor, {0, 0, 0}, wide), Clear, {});
    assert(plan && plan->target == 64);
    under[1].pos.y = 21.0f;
    assert(!Choose(under, corridor, wide, Straight(corridor, {0, 0, 0}, wide), Clear, {}));

    // Two packs that block each other are pulled together (Blackfathom Deeps, the first pool): the shore unit A has
    // line of sight only from spots past it, which all pass the Snapclaw B on the pool floor; B can only be reached
    // past A. Alone, neither can be pulled; together, A is pulled and the walk keeps 19 yards from B as well.
    std::vector<Mob> lock{{70, {40.0f, -21.0f, 0.0f}, true, false}, {71, {55.0f, 20.0f, -9.0f}, true, false}};
    PlanFromSurface(lock[1], 0.0f);
    auto const pastA = [](Point const& spot, Mob const& mob) { return mob.id != 70 || spot.x >= 50.0f; };
    // Only once the adapter allows it (after waiting for a clean single pull); the default rules never join.
    assert(!Choose(lock, corridor, wide, Straight(corridor, {0, 0, 0}, wide), pastA, {}));
    Rules joining = wide;
    joining.joinPacks = true;
    unplannable.clear();
    plan = Choose(lock, corridor, joining, Straight(corridor, {0, 0, 0}, wide), pastA, {}, &unplannable);
    assert(plan && plan->target == 70 && plan->pack.size() == 2 && plan->pull.spot.x >= 50.0f && plan->joined);
    assert(unplannable.size() == 2);
    for (Point const& q : plan->pull.walk)
        assert(Reach(q, lock[1]) >= wide.minThrow - 0.01f && Distance2d(q, lock[0].pos) >= wide.minThrow - 0.01f);
    // An allowlisted unit on a ledge above the corridor (no target of its own) joins as well.
    std::vector<Mob> ledge{{73, {40.0f, -21.0f, 0.0f}, true, false}, {74, {55.0f, 20.0f, 6.5f}, true, false}};
    assert(Targets(ledge, corridor, wide).size() == 1);
    plan = Choose(ledge, corridor, joining, Straight(corridor, {0, 0, 0}, wide), [](Point const& spot, Mob const&) {
        return spot.x >= 50.0f; }, {});
    assert(plan && plan->target == 73 && plan->pack.size() == 2);
    // A blocker that is not on the pull list (or was left alone: the adapter then drops it from the list) or is
    // avoided never joins.
    for (bool avoided : {false, true})
    {
        std::vector<Mob> held = lock;
        held[1].target = avoided;
        held[1].avoid = avoided;
        assert(!Choose(held, corridor, joining, Straight(corridor, {0, 0, 0}, wide), pastA, {}));
    }
    // A joined pull never brings more than four elites' worth to fight at once (an elite 1, any other unit half).
    std::vector<Mob> crowd = lock;
    for (uint64_t k = 0; k < 4; ++k)
        crowd.push_back({80 + k, {55.0f + 2.0f * float(k + 1), 20.0f, -9.0f}, true, false});
    for (size_t k = 2; k < crowd.size(); ++k)
        PlanFromSurface(crowd[k], 0.0f);
    for (Mob& mob : crowd)
        mob.elite = true;
    assert(!Choose(crowd, corridor, joining, Straight(corridor, {0, 0, 0}, wide), pastA, {}));
    for (Mob& mob : crowd)
        mob.elite = false;
    assert(Choose(crowd, corridor, joining, Straight(corridor, {0, 0, 0}, wide), pastA, {}));

    // Loose pulls (the Deadmines and Wailing Caverns tunnels, staging Dec 13), only with joinPacks: the walk may pass the
    // pulled pack's own units down to packWalk. The only spots in sight lie past the pack, 14 yards off the walk.
    std::vector<Mob> tunnel{{90, {33.0f, 14.0f, 0.0f}, true, false}, {91, {40.0f, 20.0f, 0.0f}, true, false}};
    auto const beyond = [](Point const& spot, Mob const&) { return spot.x >= 45.0f; };
    assert(PackOf(tunnel, 0, wide).size() == 2);
    assert(!Choose(tunnel, corridor, wide, Straight(corridor, {0, 0, 0}, wide), beyond, {}));
    plan = Choose(tunnel, corridor, joining, Straight(corridor, {0, 0, 0}, wide), beyond, {});
    assert(plan && plan->loose && !plan->joined && plan->target == 90 && plan->pack.size() == 2 && plan->pull.spot.x >= 45.0f);
    for (Point const& q : plan->pull.walk)
        assert(Distance2d(q, tunnel[0].pos) >= wide.packWalk - 0.01f && Distance2d(q, tunnel[1].pos) >= wide.packWalk - 0.01f);
    // A pack unit right beside the walk (6 yards) still blocks it.
    std::vector<Mob> beside{{92, {33.0f, 6.0f, 0.0f}, true, false}, {93, {40.0f, 12.0f, 0.0f}, true, false}};
    assert(PackOf(beside, 0, wide).size() == 2);
    assert(!Choose(beside, corridor, joining, Straight(corridor, {0, 0, 0}, wide), beyond, {}));
    // Another unit 20 yards off the walk blocks the strict rules (24 yards) and the loose ones while its aggro radius is
    // unknown; with it known (a lower-level unit, 15 yards) the loose rules keep 15 + 4 yards from it.
    std::vector<Mob> low{{95, {45.0f, 5.0f, 0.0f}, true, false}, {96, {20.0f, 20.0f, 0.0f}, false, false}};
    assert(!Choose(low, corridor, joining, Straight(corridor, {0, 0, 0}, wide), Clear, {}));
    low[1].aggro = 15.0f;
    assert(!Choose(low, corridor, wide, Straight(corridor, {0, 0, 0}, wide), Clear, {}));
    plan = Choose(low, corridor, joining, Straight(corridor, {0, 0, 0}, wide), Clear, {});
    assert(plan && plan->loose && plan->target == 95 && plan->pack.size() == 1);
    for (Point const& q : plan->pull.walk)
        assert(Distance2d(q, low[1].pos) >= 19.0f - 0.01f);
    assert(!plan->tight);
    // A unit 20 yards off the walk with an aggro radius of 17: the loose rules (21 yards) leave the target alone, the
    // last, tight try keeps only a yard more than the radius (the Stockade's facing cell rooms, staging Dec 13).
    low[1].aggro = 17.0f;
    plan = Choose(low, corridor, joining, Straight(corridor, {0, 0, 0}, wide), Clear, {});
    assert(plan && plan->loose && plan->tight && plan->target == 95);
    for (Point const& q : plan->pull.walk)
        assert(Distance2d(q, low[1].pos) >= 18.0f - 0.01f);
    Rules noTight = joining;
    noTight.tightMargin = noTight.aggroMargin;
    assert(!Choose(low, corridor, noTight, Straight(corridor, {0, 0, 0}, wide), Clear, {}));
    low[1].aggro = 15.0f;
    // An avoided unit keeps its full distance even with its aggro radius known.
    low[1].avoid = true;
    assert(!Choose(low, corridor, joining, Straight(corridor, {0, 0, 0}, wide), Clear, {}));
    // Packs: the strict rules chain neighbours of neighbours; the loose ones count only the target's own neighbours, as
    // a pulled creature's call for help does not spread further.
    std::vector<Mob> chain{{97, {40.0f, 10.0f, 0.0f}, true, false}, {98, {48.0f, 10.0f, 0.0f}, true, false},
        {99, {56.0f, 10.0f, 0.0f}, true, false}};
    Rules looseRules = wide;
    looseRules.loose = true;
    assert(PackOf(chain, 0, wide).size() == 3 && PackOf(chain, 0, looseRules).size() == 2 && PackOf(chain, 1, looseRules).size() == 3);
    // A chained pack of more than four elites is never pulled whole (the Stockade's riot); the loose rules pull the
    // target and its own neighbours.
    std::vector<Mob> riot;
    for (uint64_t k = 0; k < 7; ++k)
        riot.push_back({110 + k, {40.0f + 7.0f * float(k), 10.0f, 0.0f}, true, false});
    for (Mob& mob : riot)
        mob.elite = true;
    assert(PackOf(riot, 0, wide).size() == 7);
    assert(!Choose(riot, corridor, wide, Straight(corridor, {0, 0, 0}, wide), Clear, {}));
    plan = Choose(riot, corridor, joining, Straight(corridor, {0, 0, 0}, wide), Clear, {});
    assert(plan && plan->loose && plan->target == 110 && plan->pack.size() == 2);

    // Crowd control (the Stockade's riot, staging Dec 13): seven units within the assistance radius of the target, three
    // of them elites: 3 + 4 halves = 5, too much at once; with three casters able to hold the elites, 2.
    std::vector<Mob> brawl;
    for (uint64_t k = 0; k < 7; ++k)
        brawl.push_back({120 + k, {45.0f + 1.5f * float(k), 10.0f + (k % 2 ? 2.0f : -2.0f), 0.0f}, true, false});
    for (size_t k : {1, 3, 5})
        brawl[k].elite = true;
    assert(PackOf(brawl, 0, looseRules).size() == 7 && Near(Fighting(brawl, PackOf(brawl, 0, looseRules), 0, looseRules), 5.0f));
    assert(!Choose(brawl, corridor, joining, Straight(corridor, {0, 0, 0}, wide), Clear, {}));
    for (size_t k : {1, 3, 5})
        brawl[k].ccBy = 0b111;
    std::vector<std::pair<size_t, size_t>> held = CrowdControlFor(brawl, PackOf(brawl, 0, looseRules), 0, looseRules);
    assert(held.size() == 3 && held[0] == std::make_pair(size_t(1), size_t(0)) && held[1] == std::make_pair(size_t(3), size_t(1)) &&
        held[2] == std::make_pair(size_t(5), size_t(2)));
    plan = Choose(brawl, corridor, joining, Straight(corridor, {0, 0, 0}, wide), Clear, {});
    assert(plan && plan->target == 120 && plan->pack.size() == 7 && plan->crowdControl.size() == 3);
    for (auto const& [id, caster] : plan->crowdControl)
        assert(id != plan->target && caster < 3);
    // The party waits closer behind the tank, so the casters reach the held units in time.
    assert(Near(Distance(plan->party, Along(plan->pull.walk, Length(plan->pull.walk) - wide.holdBack)), 0.0f) && wide.holdBack < wide.partyBack);
    // Two casters: 3 at once; one: 4, still a pull; none: no pull.
    for (size_t k : {1, 3, 5})
        brawl[k].ccBy = 0b11;
    plan = Choose(brawl, corridor, joining, Straight(corridor, {0, 0, 0}, wide), Clear, {});
    assert(plan && plan->crowdControl.size() == 2);
    for (size_t k : {1, 3, 5})
        brawl[k].ccBy = 0b1;
    plan = Choose(brawl, corridor, joining, Straight(corridor, {0, 0, 0}, wide), Clear, {});
    assert(plan && plan->crowdControl.size() == 1);
    for (size_t k : {1, 3, 5})
        brawl[k].ccBy = 0;
    assert(!Choose(brawl, corridor, joining, Straight(corridor, {0, 0, 0}, wide), Clear, {}));
    // Two cell rooms facing each other across the corridor (the Stockade's entrance hall): every spot in sight of one is
    // inside the other's margin, so they are pulled together. Each holds an elite and three weaker units: 2 + 6 halves
    // = 5, too much, unless crowd control holds an elite (in a joined pull, any unit of the joined packs).
    std::vector<Mob> facing{{140, {50.0f, 20.0f, 0.0f}, true, false}, {141, {52.0f, 22.0f, 0.0f}, true, false},
        {142, {53.0f, 19.0f, 0.0f}, true, false}, {143, {51.0f, 24.0f, 0.0f}, true, false},
        {144, {51.0f, -18.0f, 0.0f}, true, false}, {145, {53.0f, -20.0f, 0.0f}, true, false},
        {146, {50.0f, -21.0f, 0.0f}, true, false}, {147, {54.0f, -17.0f, 0.0f}, true, false}};
    facing[0].elite = facing[4].elite = true;
    auto const doorway = [](Point const& spot, Mob const& mob) { return spot.x >= 44.0f && spot.x <= 56.0f && mob.pos.y > 0.0f; };
    assert(!Choose(facing, corridor, joining, Straight(corridor, {0, 0, 0}, wide), doorway, {}));
    facing[0].ccBy = facing[4].ccBy = 0b11;
    plan = Choose(facing, corridor, joining, Straight(corridor, {0, 0, 0}, wide), doorway, {});
    // Pulled through a weaker unit of the first room, so that both elites are held: 6 halves = 3.
    assert(plan && plan->joined && plan->pack.size() == 8 && plan->target != 140 && plan->target != 144 &&
        plan->crowdControl.size() == 2);
    // With one caster, whichever target holds the other room's elite: 1 + 6 halves = 4.
    facing[0].ccBy = facing[4].ccBy = 0b1;
    plan = Choose(facing, corridor, joining, Straight(corridor, {0, 0, 0}, wide), doorway, {});
    assert(plan && plan->joined && plan->crowdControl.size() == 1);
    // Never the pull target, never a unit that is not elite or that nobody can hold, never one only chained to the
    // target (it does not come), and nothing in a pack with a single elite.
    for (size_t k : {1, 3, 5})
        brawl[k].ccBy = 0b111;
    brawl[0].elite = true;
    brawl[0].ccBy = 0b111;
    held = CrowdControlFor(brawl, PackOf(brawl, 0, looseRules), 0, looseRules);
    assert(held.size() == 3 && std::none_of(held.begin(), held.end(), [](auto const& h) { return h.first == 0; }));
    std::vector<Mob> single = brawl;
    for (Mob& mob : single)
        mob.elite = false;
    single[2].elite = true;
    single[2].ccBy = 0b1;
    assert(CrowdControlFor(single, PackOf(single, 0, looseRules), 0, looseRules).empty());
    std::vector<Mob> chained{{130, {40.0f, 10.0f, 0.0f}, true, false}, {131, {48.0f, 10.0f, 0.0f}, true, false},
        {132, {56.0f, 10.0f, 0.0f}, true, false}};
    for (Mob& mob : chained)
    {
        mob.elite = true;
        mob.ccBy = 0b11;
    }
    held = CrowdControlFor(chained, PackOf(chained, 0, wide), 0, wide);
    assert(PackOf(chained, 0, wide).size() == 3 && held.size() == 1 && held[0].first == 1);
    // Crowd control by class: Polymorph for mages on beasts, humanoids and critters; openers that hit break it.
    assert(CrowdControls(8).size() == 1 && CrowdControls(8)[0].spell == 118 && CrowdControls(8)[0].types == 0b11000001);
    for (uint8_t c : {1, 2, 3, 4, 5, 6, 7, 9, 10, 11})
        assert(CrowdControls(c).empty());
    assert(Openers(1)[0].damages && !Openers(1)[1].damages && Openers(2)[0].damages && !Openers(2)[1].damages);

    // After a fight.
    Vitals tankAlive{true, true, false, false, 80, -1};
    Vitals healerAlive{true, false, true, false, 90, 60};
    Vitals dps{true, false, false, false, 90, 50};
    Vitals dead{false, false, false, false, 0, 0};
    assert(Judge({tankAlive, healerAlive, dps}) == AfterFight::Continue);
    assert(Judge({tankAlive, healerAlive, dead}) == AfterFight::AwaitResurrection);
    Vitals tankDead = tankAlive, healerDead = healerAlive;
    tankDead.alive = healerDead.alive = false;
    assert(Judge({tankDead, healerAlive, dps}) == AfterFight::AwaitResurrection);
    assert(Judge({tankDead, healerDead, dps}) == AfterFight::Wipe);
    assert(Judge({dead, dead}) == AfterFight::Wipe);

    // Resting before the next pull.
    assert(Rested({tankAlive, healerAlive, dps}, 0s) == Rest::Waiting);  // healer mana 60 < 70
    healerAlive.mana = 75;
    assert(Rested({tankAlive, healerAlive, dps}, 0s) == Rest::Ready);
    Vitals drinking = dps;
    drinking.sitting = true;
    assert(Rested({tankAlive, healerAlive, drinking}, 0s) == Rest::Waiting);
    healerAlive.mana = 45;
    tankAlive.health = 60;
    assert(Rested({tankAlive, healerAlive, dps}, 30s) == Rest::Waiting);
    assert(Rested({tankAlive, healerAlive, dps}, 95s) == Rest::Ready);
    healerAlive.mana = 10;
    assert(Rested({tankAlive, healerAlive, dps}, 120s) == Rest::Waiting);
    assert(Rested({tankAlive, healerAlive, dps}, 181s) == Rest::Stalled);
    assert(Rested({tankAlive, dead}, 0s) == Rest::Waiting);
    // Before a boss: 90% health and healer mana, 60% for the others; after 90 seconds 80/70/40.
    Vitals tankFull{true, true, false, false, 95, -1}, healerFull{true, false, true, false, 95, 95}, dpsFull{true, false, false, false, 95, 65};
    assert(Rested({tankFull, healerFull, dpsFull}, 0s, true) == Rest::Ready);
    Vitals healerMost = healerFull;
    healerMost.mana = 75;
    assert(Rested({tankFull, healerMost, dpsFull}, 0s) == Rest::Ready);
    assert(Rested({tankFull, healerMost, dpsFull}, 30s, true) == Rest::Waiting);
    assert(Rested({tankFull, healerMost, dpsFull}, 95s, true) == Rest::Ready);
    healerMost.mana = 65;
    assert(Rested({tankFull, healerMost, dpsFull}, 95s, true) == Rest::Waiting);
    assert(Rested({tankFull, healerMost, dpsFull}, 181s, true) == Rest::Stalled);
    // Before a boss the tank also needs a damage cooldown ready, for up to three minutes; trash pulls do not wait.
    Vitals tankSpent = tankFull;
    tankSpent.braced = false;
    assert(Rested({tankSpent, healerFull, dpsFull}, 0s, true) == Rest::Bracing);
    assert(Rested({tankSpent, healerFull, dpsFull}, 179s, true) == Rest::Bracing);
    assert(Rested({tankSpent, healerFull, dpsFull}, 180s, true) == Rest::Ready);
    assert(Rested({tankSpent, healerFull, dpsFull}, 0s) == Rest::Ready);
    assert(Rested({tankSpent, healerMost, dpsFull}, 30s, true) == Rest::Waiting);  // health and mana come first
    assert(TankCooldowns(1) == std::vector<uint32_t>({871, 12975}));
    assert(TankCooldowns(8).empty());  // mages do not tank
    for (uint8_t cls : {1, 2, 6, 10, 11})
        assert(CanTankClass(cls) && !TankCooldowns(cls).empty());

    // Body pulls: the tank walks on from the spot to the target, so a unit beside that
    // stretch (but clear of the spot itself) rules the spot out.
    {
        Rules body;
        std::vector<Mob> field{{1, {0, 0, 0}, true, false}, {2, {5, 20, 0}, false, false}};
        Candidate spot;
        spot.spot = {24, 0, 0};
        spot.walk = Sample({{40, 0, 0}, {24, 0, 0}});
        assert(Isolated(spot, field, 0, {0}, body));
        body.bodyPull = true;
        assert(!Isolated(spot, field, 0, {0}, body));
        assert(IsolationProblem(spot, field, 0, {0}, body).rfind("walk-in passes unit 1 at ", 0) == 0);
        field[1].pos = {5, 30, 0};
        assert(Isolated(spot, field, 0, {0}, body));
        // Pack members next to the target do not count.
        field.push_back({3, {3, 3, 0}, true, false});
        assert(Isolated(spot, field, 0, {0, 2}, body));
    }

    // Openers by class and level (SpellLevels.dbc), best first; other classes cannot tank.
    assert(Openers(1).size() == 2 && Openers(1)[0].spell == 57755 && Openers(1)[1].level == 12);
    assert(Openers(2).back().spell == 20271 && Openers(2).back().level == 5);
    assert(Openers(11).back().spell == 8921 && Openers(10).front().spell == 115546);
    assert(Openers(6).front().spell == 56222);
    assert(CanTankClass(1) && CanTankClass(2) && CanTankClass(6) && CanTankClass(10) && CanTankClass(11));
    assert(!CanTankClass(3) && !CanTankClass(4) && !CanTankClass(5) && !CanTankClass(7) && !CanTankClass(8) && !CanTankClass(9));
    for (uint8_t c : {1, 2, 6, 10, 11})
        for (size_t i = 0; i < Openers(c).size(); ++i)
            assert(Openers(c)[i].level >= 1 && Openers(c)[i].level <= 90 && Openers(c)[i].name);
    return 0;
}
