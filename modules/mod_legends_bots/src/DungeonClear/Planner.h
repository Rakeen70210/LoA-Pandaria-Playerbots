#ifndef LEGENDS_BOTS_DUNGEON_CLEAR_PLANNER_H
#define LEGENDS_BOTS_DUNGEON_CLEAR_PLANNER_H

// Pure pull planning and recovery policy for Dungeon Clear. No game headers: the
// world-thread adapter supplies unit positions, navmesh walks and line of sight.
//
// The rules come from ordinary-party staging runs in normal Utgarde Keep: a pack is
// pulled from 19-28 yards with a ranged pull, and the tank's whole walk to the pull
// spot stays 24 yards from every other unit, so nothing else joins.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace LegendsBots::DungeonClear
{
struct Point
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline float Distance2d(Point const& a, Point const& b)
{
    return std::hypot(a.x - b.x, a.y - b.y);
}

inline float Distance(Point const& a, Point const& b)
{
    float const dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

inline float Length(std::vector<Point> const& path)
{
    float length = 0.0f;
    for (size_t i = 1; i < path.size(); ++i)
        length += Distance(path[i - 1], path[i]);
    return length;
}

// Even samples along a polyline, both ends included.
inline std::vector<Point> Sample(std::vector<Point> const& path, float step = 1.0f)
{
    std::vector<Point> samples;
    for (size_t i = 0; i + 1 < path.size(); ++i)
    {
        Point const& a = path[i];
        Point const& b = path[i + 1];
        size_t const n = std::max<size_t>(1, size_t(Distance(a, b) / step));
        for (size_t k = 0; k < n; ++k)
        {
            float const t = float(k) / float(n);
            samples.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t});
        }
    }
    if (!path.empty())
        samples.push_back(path.back());
    return samples;
}

// The point a walking distance along a polyline, clamped to its ends.
inline Point Along(std::vector<Point> const& path, float distance)
{
    if (path.empty())
        return {};
    if (distance <= 0.0f)
        return path.front();
    for (size_t i = 1; i < path.size(); ++i)
    {
        float const leg = Distance(path[i - 1], path[i]);
        if (distance <= leg && leg > 0.0f)
        {
            float const t = distance / leg;
            Point const& a = path[i - 1];
            Point const& b = path[i];
            return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
        }
        distance -= leg;
    }
    return path.back();
}

// Index of the route sample closest to a point (2D), or 0 for an empty route.
inline size_t Nearest(std::vector<Point> const& route, Point const& p)
{
    size_t best = 0;
    float bestDistance = 0.0f;
    for (size_t i = 0; i < route.size(); ++i)
    {
        float const d = Distance2d(route[i], p);
        if (i == 0 || d < bestDistance)
        {
            best = i;
            bestDistance = d;
        }
    }
    return best;
}

struct Rules
{
    float minThrow = 19.0f;        // closest the tank stands to the pack before the pull
    float maxThrow = 28.0f;        // inside the 30-yard reach of every supported ranged pull
    float isolation = 24.0f;       // from every unit outside the pack, along the whole walk
    float avoidIsolation = 36.0f;  // from units the route must never pull (a patrolling boss)
    float packRadius = 10.0f;      // creature assistance radius: these come together
    float packHeight = 5.0f;
    float otherFloor = 12.0f;      // units this far above or below do not count
    float corridor = 26.0f;        // pull targets lie this close to the route...
    float corridorHeight = 5.0f;   // ...on the route's floor
    float partyBack = 14.0f;       // the party waits this far back along the tank's walk
    bool bodyPull = false;         // no ranged pull: the tank walks on from the spot to the target
};

struct Mob
{
    uint64_t id = 0;
    Point pos;
    bool target = false;  // allowlisted for the current segment
    bool avoid = false;   // must never be pulled: wider isolation, and its pack is never pulled
};

struct Candidate
{
    uint32_t key = 0;          // stable key of this spot for retry bookkeeping
    Point spot;
    std::vector<Point> walk;   // the tank's sampled walk to the spot, both ends included
};

struct Plan
{
    uint64_t target = 0;
    std::vector<uint64_t> pack;
    Candidate pull;
    Point party;
};

using Rejected = std::set<std::pair<uint64_t, uint32_t>>;

inline bool InCorridor(Point const& p, std::vector<Point> const& route, Rules const& rules)
{
    for (Point const& q : route)
        if (Distance2d(p, q) <= rules.corridor && std::fabs(p.z - q.z) <= rules.corridorHeight)
            return true;
    return false;
}

// Units within the assistance radius of each other, transitively.
inline std::vector<size_t> PackOf(std::vector<Mob> const& mobs, size_t index, Rules const& rules)
{
    std::vector<size_t> pack{index};
    std::vector<bool> seen(mobs.size(), false);
    seen[index] = true;
    for (size_t i = 0; i < pack.size(); ++i)
        for (size_t j = 0; j < mobs.size(); ++j)
            if (!seen[j] && Distance2d(mobs[pack[i]].pos, mobs[j].pos) <= rules.packRadius &&
                std::fabs(mobs[pack[i]].pos.z - mobs[j].pos.z) <= rules.packHeight)
            {
                seen[j] = true;
                pack.push_back(j);
            }
    return pack;
}

// Allowlisted units on this part of the route, in the order the route reaches them.
inline std::vector<size_t> Targets(std::vector<Mob> const& mobs, std::vector<Point> const& route, Rules const& rules)
{
    std::vector<std::pair<size_t, size_t>> order;
    for (size_t i = 0; i < mobs.size(); ++i)
        if (mobs[i].target && !mobs[i].avoid && InCorridor(mobs[i].pos, route, rules))
            order.emplace_back(Nearest(route, mobs[i].pos), i);
    std::stable_sort(order.begin(), order.end(),
        [](auto const& a, auto const& b) { return a.first < b.first; });
    std::vector<size_t> targets;
    for (auto const& entry : order)
        targets.push_back(entry.second);
    return targets;
}

// The spot is in pull range and the walk there never brings the tank closer to anyone than
// allowed. A tank already inside a margin (after a fight) may not walk any closer.
inline bool Isolated(Candidate const& candidate, std::vector<Mob> const& mobs, size_t target,
    std::vector<size_t> const& pack, Rules const& rules)
{
    float const range = Distance2d(candidate.spot, mobs[target].pos);
    if (candidate.walk.empty() || range < rules.minThrow || range > rules.maxThrow ||
        std::fabs(candidate.spot.z - mobs[target].pos.z) > rules.otherFloor)
        return false;
    // A body pull carries on from the spot to the target, so nothing outside the pack may
    // be near that last stretch either.
    std::vector<Point> const onward = rules.bodyPull ? Sample({candidate.spot, mobs[target].pos}) : std::vector<Point>{};
    for (size_t j = 0; j < mobs.size(); ++j)
    {
        bool const inPack = std::find(pack.begin(), pack.end(), j) != pack.end();
        float const need = inPack ? rules.minThrow : mobs[j].avoid ? rules.avoidIsolation : rules.isolation;
        float const start = Distance2d(candidate.walk.front(), mobs[j].pos);
        float const limit = std::min(need, start - 0.5f);
        for (Point const& q : candidate.walk)
            if (std::fabs(q.z - mobs[j].pos.z) <= rules.otherFloor && Distance2d(q, mobs[j].pos) < limit)
                return false;
        if (!inPack)
            for (Point const& q : onward)
                if (std::fabs(q.z - mobs[j].pos.z) <= rules.otherFloor && Distance2d(q, mobs[j].pos) < need)
                    return false;
    }
    return true;
}

// Ranged pull openers in order of preference; the tank uses the first it knows and has ready.
// Learn levels from the 5.4.8 client's SpellLevels.dbc. A tank that knows none of them
// (a warrior below 12, a monk below 14) walks in instead: Rules::bodyPull.
struct Opener
{
    uint32_t spell;
    uint8_t level;
    char const* name;
};

inline std::vector<Opener> const& Openers(uint8_t playerClass)
{
    // Class ids as in SharedDefines.h: warrior 1, paladin 2, death knight 6, monk 10, druid 11.
    static std::vector<Opener> const none;
    static std::vector<Opener> const warrior{{57755, 22, "Heroic Throw"}, {355, 12, "Taunt"}};
    static std::vector<Opener> const paladin{{31935, 10, "Avenger's Shield"}, {62124, 15, "Reckoning"}, {20271, 5, "Judgment"}};
    static std::vector<Opener> const deathKnight{{56222, 58, "Dark Command"}, {49576, 55, "Death Grip"}, {45477, 55, "Icy Touch"}};
    static std::vector<Opener> const monk{{115546, 14, "Provoke"}};
    static std::vector<Opener> const druid{{770, 28, "Faerie Fire"}, {6795, 8, "Growl"}, {8921, 3, "Moonfire"}};
    switch (playerClass)
    {
        case 1: return warrior;
        case 2: return paladin;
        case 6: return deathKnight;
        case 10: return monk;
        case 11: return druid;
        default: return none;
    }
}

inline bool CanTankClass(uint8_t playerClass)
{
    return !Openers(playerClass).empty();
}

// Why Isolated() turns a spot down, for the adapter's debug log; empty if it does not.
inline std::string IsolationProblem(Candidate const& candidate, std::vector<Mob> const& mobs, size_t target,
    std::vector<size_t> const& pack, Rules const& rules)
{
    auto const yards = [](float value) { return std::to_string(int(value + 0.5f)) + " yd"; };
    float const range = Distance2d(candidate.spot, mobs[target].pos);
    if (candidate.walk.empty())
        return "no walk";
    if (range < rules.minThrow || range > rules.maxThrow)
        return "range " + yards(range);
    if (std::fabs(candidate.spot.z - mobs[target].pos.z) > rules.otherFloor)
        return "other floor";
    std::vector<Point> const onward = rules.bodyPull ? Sample({candidate.spot, mobs[target].pos}) : std::vector<Point>{};
    for (size_t j = 0; j < mobs.size(); ++j)
    {
        bool const inPack = std::find(pack.begin(), pack.end(), j) != pack.end();
        float const need = inPack ? rules.minThrow : mobs[j].avoid ? rules.avoidIsolation : rules.isolation;
        float const start = Distance2d(candidate.walk.front(), mobs[j].pos);
        float const limit = std::min(need, start - 0.5f);
        for (Point const& q : candidate.walk)
            if (std::fabs(q.z - mobs[j].pos.z) <= rules.otherFloor && Distance2d(q, mobs[j].pos) < limit)
                return std::string("walk passes ") + (inPack ? "pack unit " : "unit ") + std::to_string(j) + " at " +
                    yards(Distance2d(q, mobs[j].pos));
        if (!inPack)
            for (Point const& q : onward)
                if (std::fabs(q.z - mobs[j].pos.z) <= rules.otherFloor && Distance2d(q, mobs[j].pos) < need)
                    return "walk-in passes unit " + std::to_string(j) + " at " + yards(Distance2d(q, mobs[j].pos));
    }
    return {};
}

// The first pack along the route that can be pulled cleanly, or nothing. Targets that
// produced no usable spot are reported so the adapter can skip them after a while.
inline std::optional<Plan> Choose(std::vector<Mob> const& mobs, std::vector<Point> const& route, Rules const& rules,
    std::function<std::vector<Candidate>(Mob const&)> const& candidates,
    std::function<bool(Point const&, Mob const&)> const& lineOfSight,
    Rejected const& rejected, std::vector<uint64_t>* unplannable = nullptr)
{
    for (size_t i : Targets(mobs, route, rules))
    {
        std::vector<size_t> const pack = PackOf(mobs, i, rules);
        bool const guarded = std::any_of(pack.begin(), pack.end(), [&](size_t j) { return mobs[j].avoid; });
        if (!guarded)
            for (Candidate const& candidate : candidates(mobs[i]))
            {
                if (rejected.count({mobs[i].id, candidate.key}) || !Isolated(candidate, mobs, i, pack, rules) ||
                    !lineOfSight(candidate.spot, mobs[i]))
                    continue;
                Plan plan;
                plan.target = mobs[i].id;
                for (size_t j : pack)
                    plan.pack.push_back(mobs[j].id);
                plan.pull = candidate;
                plan.party = Along(candidate.walk, std::max(0.0f, Length(candidate.walk) - rules.partyBack));
                return plan;
            }
        if (unplannable)
            unplannable->push_back(mobs[i].id);
    }
    return std::nullopt;
}

// Party vitals in percent; mana is negative for members without mana.
struct Vitals
{
    bool alive = true;
    bool tank = false;
    bool healer = false;
    bool sitting = false;  // eating or drinking
    float health = 100.0f;
    float mana = -1.0f;
};

enum class AfterFight { Continue, AwaitResurrection, Wipe };

inline AfterFight Judge(std::vector<Vitals> const& party)
{
    bool anyAlive = false, anyDead = false, tankDead = false, healerDead = false;
    for (Vitals const& member : party)
    {
        anyAlive |= member.alive;
        anyDead |= !member.alive;
        tankDead |= member.tank && !member.alive;
        healerDead |= member.healer && !member.alive;
    }
    if (!anyAlive || (tankDead && healerDead))
        return AfterFight::Wipe;
    return anyDead ? AfterFight::AwaitResurrection : AfterFight::Continue;
}

enum class Rest { Ready, Waiting, Stalled };

// Wait for health and the healer's mana before the next pull. A boss gets a higher bar, since
// a boss fight runs longer than a trash pull. After 90 seconds a lower bar is accepted; after
// three minutes without reaching it the adapter pauses.
inline Rest Rested(std::vector<Vitals> const& party, std::chrono::seconds waited, bool boss = false)
{
    auto const meets = [&party](float health, float healerMana, float otherMana)
    {
        for (Vitals const& member : party)
            if (!member.alive || member.sitting || member.health < health ||
                (member.mana >= 0.0f && member.mana < (member.healer ? healerMana : otherMana)))
                return false;
        return true;
    };
    bool const ready = boss ? meets(90.0f, 90.0f, 60.0f) || (waited >= std::chrono::seconds(90) && meets(80.0f, 70.0f, 40.0f)) :
        meets(70.0f, 70.0f, 40.0f) || (waited >= std::chrono::seconds(90) && meets(55.0f, 40.0f, 20.0f));
    if (ready)
        return Rest::Ready;
    return waited >= std::chrono::seconds(180) ? Rest::Stalled : Rest::Waiting;
}
}

#endif
