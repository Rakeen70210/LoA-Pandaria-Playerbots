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

// The value tuples of every `INSERT INTO `table` ... VALUES (...), (...);` in a SQL file.
// Enough SQL for the route rows: numbers and single-quoted strings with backslash escapes.
std::vector<std::vector<std::string>> Rows(std::string const& sql, std::string const& table)
{
    std::vector<std::vector<std::string>> rows;
    std::string const head = "INSERT INTO `" + table + "`";
    for (size_t at = sql.find(head); at != std::string::npos; at = sql.find(head, at + 1))
    {
        size_t i = sql.find("VALUES", at) + 6;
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
            rows.push_back(row);
            ++i;
        }
    }
    return rows;
}

uint32_t U(std::string const& s) { return uint32_t(std::stoul(s)); }
float F(std::string const& s) { return std::stof(s); }

Assembly ShippedRoutes()
{
    std::ifstream file("modules/mod_legends_bots/data/sql/world/DungeonRoutes/install.sql");
    assert(file && "run from the repository root");
    std::string const sql{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    std::vector<RouteRow> routes;
    for (auto const& r : Rows(sql, "legends_dungeon_route"))
        routes.push_back({U(r[0]), U(r[1]), U(r[2]), r[3], U(r[4]), U(r[5]) != 0});
    std::vector<SegmentRow> segments;
    for (auto const& r : Rows(sql, "legends_dungeon_segment"))
        segments.push_back({U(r[0]), U(r[1]), r[2], r[3], F(r[4]), U(r[5]), {F(r[6]), F(r[7]), F(r[8])},
            {F(r[9]), F(r[10]), F(r[11])}, F(r[12]), U(r[13]), F(r[14])});
    std::vector<PointRow> points;
    for (auto const& r : Rows(sql, "legends_dungeon_point"))
        points.push_back({U(r[0]), U(r[1]), U(r[2]), {F(r[3]), F(r[4]), F(r[5])}});
    std::vector<UnitRow> units;
    for (auto const& r : Rows(sql, "legends_dungeon_unit"))
        units.push_back({U(r[0]), U(r[1]), U(r[2]), r[3]});
    return Assemble(routes, segments, points, units);
}

bool Mentions(std::vector<std::string> const& problems, std::string const& text)
{
    for (std::string const& problem : problems)
        if (problem.find(text) != std::string::npos)
            return true;
    return false;
}

void TestRouteRows()
{
    // The shipped rows: one clean route, the whole of Utgarde Keep (Normal), as accepted on staging.
    Assembly const shipped = ShippedRoutes();
    assert(shipped.problems.empty() && shipped.disabled.empty() && shipped.routes.size() == 1);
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
    assert(Defeated(keleseth.name) == "Prince Keleseth is defeated.");
    assert(Defeated(twins.name) == "Skarvald the Constructor and Dalronn the Controller are defeated.");

    // A route that stops before its last boss only finishes; one ending with a boss completes the dungeon.
    Route partial = uk;
    partial.segments.resize(5);
    assert(!CompletesDungeon(partial) && !CompletesDungeon(Route{}));

    // Each kind of broken row refuses its whole route with a reason; good routes still load.
    RouteRow const good{7, 33, 1, "Good", 15, true};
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
    RouteRow bad{9, 34, 1, "Bad", 20, true};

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
    assert(plan && plan->target == 1 && plan->pack.size() == 1);
    assert(Distance2d(plan->pull.spot, marrah.pos) <= rules.maxThrow && Distance2d(plan->party, tank) < 1.0f);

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
    inside.walk = Sample({{10, 0, 0}, {10, 5, 0}, {38, 0, 0}});
    assert(!Isolated(inside, margin, 0, {0}, wide));
    // Out of pull range.
    inside.walk = Sample({{10, 0, 0}, {30, 0, 0}});
    inside.spot = {30, 0, 0};
    assert(!Isolated(inside, margin, 0, {0}, wide));
    // Outside the corridor: not a target at all.
    std::vector<Mob> far{{50, {40.0f, 40.0f, 0.0f}, true, false}};
    assert(Targets(far, corridor, wide).empty());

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
