// Policy test for Legends Dungeon Clear (modules/mod_legends_bots/src/DungeonClear/Planner.h).
// Build: g++ -std=c++17 -Wall -Wextra -Werror contrib/playerbots/test_legends_dungeon_clear.cpp -o /tmp/t && /tmp/t
#include "../../modules/mod_legends_bots/src/DungeonClear/Planner.h"
#include "../../modules/mod_legends_bots/src/DungeonClear/Route.h"

#include <cassert>
#include <cmath>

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

int main()
{
    // Geometry helpers.
    std::vector<Point> const line{{0, 0, 0}, {10, 0, 0}};
    std::vector<Point> const samples = Sample(line, 1.0f);
    assert(samples.size() == 11 && Near(samples[5].x, 5.0f) && Near(samples.back().x, 10.0f));
    assert(Near(Length(line), 10.0f));
    assert(Near(Along(line, 4.0f).x, 4.0f) && Near(Along(line, 40.0f).x, 10.0f) && Near(Along(line, -1.0f).x, 0.0f));
    assert(Nearest(samples, {6.2f, 3.0f, 0.0f}) == 6);

    // Utgarde Keep (Normal) entrance section, from the staging world data.
    Route const* uk = FindRoute(574, 1);
    assert(uk && uk->segments.size() == 5 && !FindRoute(574, 2));
    Segment const& entrance = uk->segments.front();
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
    return 0;
}
