#ifndef LEGENDS_BOTS_DUNGEON_CLEAR_PLANNER_H
#define LEGENDS_BOTS_DUNGEON_CLEAR_PLANNER_H

// Pure pull planning and recovery policy for Dungeon Clear. No game headers: the
// world-thread adapter supplies unit positions, navmesh walks and line of sight.
//
// The rules come from ordinary-party staging runs in normal Utgarde Keep: a pack is
// pulled from 19-28 yards with a ranged pull, and the tank's whole walk to the pull
// spot stays 24 yards from every other unit, so nothing else joins. Two packs that block
// each other's spots are pulled together (Choose), and a unit in deep water is planned
// from the surface above it (PlanFromSurface).

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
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
// The route point nearest to p, counting height: on a spiral stair (Shadowfang Keep's towers) the same spot of the
// floor plan comes up again ten yards higher, and the flat distance sent the run's travel back down a floor.
inline size_t Nearest(std::vector<Point> const& route, Point const& p)
{
    size_t best = 0;
    float bestDistance = 0.0f;
    for (size_t i = 0; i < route.size(); ++i)
    {
        float const d = Distance(route[i], p);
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
    float holdBack = 5.0f;         // ...and only this far when crowd control holds units of the pack: the casters
                                   // must reach them (30 yards) before they reach the tank
    bool bodyPull = false;         // no ranged pull: the tank walks on from the spot to the target
    float maxFighting = 4.0f;      // most a pull may bring to fight at once: an elite counts 1, any other unit half,
                                   // units held by crowd control nothing (see Fighting)
    bool joinPacks = false;        // allow joined pulls: the adapter sets this only after waiting for a clean pull
    // Loose pulls (see Choose), with the joined ones: the walk may pass the pulled pack's own units down to
    // `packWalk` (they come with the pull either way), and keeps from everyone else their own aggro radius plus
    // `aggroMargin` where the adapter knows it, never more than `isolation`.
    float packWalk = 10.0f;
    float aggroMargin = 4.0f;
    float tightMargin = 1.0f;      // the last try before units are left alone (see Choose)
    bool loose = false;
};

struct Mob
{
    uint64_t id = 0;
    Point pos;
    bool target = false;  // allowlisted for the current segment
    bool avoid = false;   // must never be pulled: wider isolation, and its pack is never pulled
    float depth = 0.0f;   // in deep water: `pos` is on the surface above it, the unit this far below
    float aggro = 0.0f;   // its aggro radius against the tank (level difference included); 0 = unknown
    bool elite = false;
    uint32_t ccBy = 0;    // the party's crowd-control casters that can hold this unit (bit = caster index)
};

// How close the tank's walk to a pull spot may come to a unit: a unit of the pack being pulled, an avoided unit
// (a patrolling boss), or anyone else.
inline float Need(Mob const& mob, bool inPack, Rules const& rules)
{
    if (inPack)
        return rules.loose ? rules.packWalk : rules.minThrow;
    if (mob.avoid)
        return rules.avoidIsolation;
    return rules.loose && mob.aggro > 0.0f ? std::min(rules.isolation, mob.aggro + rules.aggroMargin) : rules.isolation;
}

// A unit in deep water (on a pool floor, say) is planned as if it stood on the surface above it. Pulled from the
// surface, it swims up to the tank (staging, Blackfathom Deeps, Dec 12); its own floor is usually an island the
// party cannot walk to. Shallower units keep their own height.
inline void PlanFromSurface(Mob& mob, float surface, float minDepth = 3.0f)
{
    if (surface - mob.pos.z >= minDepth)
    {
        mob.depth = surface - mob.pos.z;
        mob.pos.z = surface;
    }
}

// Where the unit really is: under the surface for a unit in deep water.
inline Point Body(Mob const& mob)
{
    return {mob.pos.x, mob.pos.y, mob.pos.z - mob.depth};
}

// How far a point on the route is from a unit: across the floor, and also down to a unit in deep water (a pull's
// reach and a creature's aggro radius both count the depth).
inline float Reach(Point const& p, Mob const& mob)
{
    float const across = Distance2d(p, mob.pos);
    return mob.depth > 0.0f ? std::sqrt(across * across + mob.depth * mob.depth) : across;
}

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
    bool joined = false;  // packs that block each other, pulled together
    bool loose = false;   // planned with the loose rules (see Choose)
    bool tight = false;   // ...with the tight margin
    std::vector<std::pair<uint64_t, size_t>> crowdControl;  // (unit, caster index): held out of the fight (CrowdControlFor)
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
    // The strict rules chain packs (a neighbour's neighbour counts). A creature the tank pulls only calls the units
    // within the assistance radius of itself, and those do not call others in turn (Creature::CallAssistance), so the
    // loose rules count only the target's own neighbours: a courtyard of geists 8 yards apart is not one pack of ten.
    for (size_t i = 0; i < (rules.loose ? size_t(1) : pack.size()); ++i)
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

// The spot is in pull range of the target, on its floor, and has a walk.
inline bool InReach(Candidate const& candidate, Mob const& mob, Rules const& rules)
{
    return !candidate.walk.empty() && Distance2d(candidate.spot, mob.pos) >= rules.minThrow &&
        Reach(candidate.spot, mob) <= rules.maxThrow && std::fabs(candidate.spot.z - mob.pos.z) <= rules.otherFloor;
}

// The units the walk to a spot brings the tank too close to: pack units closer than the closest pull distance,
// others closer than their margin. A tank already inside a margin (after a fight) may not walk any closer. The
// first such unit only, unless `all`.
inline std::vector<size_t> Crowding(Candidate const& candidate, std::vector<Mob> const& mobs, size_t target,
    std::vector<size_t> const& pack, Rules const& rules, bool all = false)
{
    std::vector<size_t> out;
    // A body pull carries on from the spot to the target, so nothing outside the pack may
    // be near that last stretch either.
    std::vector<Point> const onward = rules.bodyPull ? Sample({candidate.spot, mobs[target].pos}) : std::vector<Point>{};
    for (size_t j = 0; j < mobs.size() && (all || out.empty()); ++j)
    {
        bool const inPack = std::find(pack.begin(), pack.end(), j) != pack.end();
        float const need = Need(mobs[j], inPack, rules);
        float const start = Reach(candidate.walk.front(), mobs[j]);
        float const limit = std::min(need, start - 0.5f);
        bool close = false;
        for (Point const& q : candidate.walk)
            close = close || (std::fabs(q.z - mobs[j].pos.z) <= rules.otherFloor && Reach(q, mobs[j]) < limit);
        if (!inPack)
            for (Point const& q : onward)
                close = close || (std::fabs(q.z - mobs[j].pos.z) <= rules.otherFloor && Reach(q, mobs[j]) < need);
        if (close)
            out.push_back(j);
    }
    return out;
}

// Crowd control a party member casts on one unit of a pulled pack, so that the pack is fought a few units at a time.
// `types` is a creature type mask (bit type - 1, as Unit::GetCreatureTypeMask). Bots cast it with their own "cc"
// strategy on the unit carrying their "rti cc" raid icon, which in a dungeon is the only unit they will hold.
struct CrowdControlSpell
{
    uint32_t spell;
    char const* name;
    uint32_t types;
};

inline std::vector<CrowdControlSpell> const& CrowdControls(uint8_t playerClass)
{
    // Class ids as in SharedDefines.h (mage 8); creature types beast 1, humanoid 7, critter 8. Only crowd control a
    // staging run has shown the bots casting from a mark is listed: Polymorph (the Stockade, Dec 13).
    static std::vector<CrowdControlSpell> const none;
    static std::vector<CrowdControlSpell> const mage{{118, "Polymorph", (1u << 0) | (1u << 6) | (1u << 7)}};
    switch (playerClass)
    {
        case 8: return mage;
        default: return none;
    }
}

// The units of a pack the party's crowd control holds out of the fight, as (unit index, caster index) pairs. Only a
// pack with two or more elites is controlled (one elite and its weaker friends is an ordinary pull), never the pull
// target, only elites within the assistance radius of the target (those come with it; in a joined pull every unit
// comes), each caster on one unit. The Stockade's riot (staging, Dec 13): three elites and four prisoners pulled
// together killed a level-24 party.
inline std::vector<std::pair<size_t, size_t>> CrowdControlFor(std::vector<Mob> const& mobs, std::vector<size_t> const& pack,
    size_t target, Rules const& rules, bool joined = false)
{
    std::vector<std::pair<size_t, size_t>> out;
    if (std::count_if(pack.begin(), pack.end(), [&mobs](size_t j) { return mobs[j].elite; }) < 2)
        return out;
    uint32_t used = 0;
    for (size_t j : pack)
    {
        if (j == target || !mobs[j].elite || !mobs[j].ccBy || (!joined && (Distance2d(mobs[j].pos, mobs[target].pos) > rules.packRadius ||
            std::fabs(mobs[j].pos.z - mobs[target].pos.z) > rules.packHeight)))
            continue;
        for (size_t c = 0; c < 32; ++c)
            if ((mobs[j].ccBy & (1u << c)) && !(used & (1u << c)))
            {
                used |= 1u << c;
                out.emplace_back(j, c);
                break;
            }
    }
    return out;
}

// How much of a pack fights at once: an elite counts 1 and any other unit half (the Stockade's Petty Criminals die to
// two Frostbolts), and units the crowd control holds do not count. Staging, the Stockade (Dec 13): three elites and four
// prisoners (5) killed a level-24 party; held down to one elite and the four (3) they did not, nor did four Riverpaw
// elites (4), while five (5) did.
inline float Fighting(std::vector<Mob> const& mobs, std::vector<size_t> const& pack, size_t target, Rules const& rules,
    bool joined = false)
{
    std::vector<std::pair<size_t, size_t>> const held = CrowdControlFor(mobs, pack, target, rules, joined);
    float weight = 0.0f;
    for (size_t j : pack)
        if (std::none_of(held.begin(), held.end(), [j](auto const& hold) { return hold.first == j; }))
            weight += mobs[j].elite ? 1.0f : 0.5f;
    return weight;
}

// The plan for pulling `target` (a mob index) with its pack from a spot: the party waits back along the tank's walk.
inline Plan MakePlan(std::vector<Mob> const& mobs, size_t target, std::vector<size_t> const& pack, Candidate const& candidate,
    Rules const& rules, bool joined = false)
{
    Plan plan;
    plan.target = mobs[target].id;
    for (size_t j : pack)
        plan.pack.push_back(mobs[j].id);
    plan.pull = candidate;
    for (auto const& [j, caster] : CrowdControlFor(mobs, pack, target, rules, joined))
        plan.crowdControl.emplace_back(mobs[j].id, caster);
    float const back = plan.crowdControl.empty() ? rules.partyBack : rules.holdBack;
    plan.party = Along(candidate.walk, std::max(0.0f, Length(candidate.walk) - back));
    return plan;
}

// The spot is in pull range and the walk there never brings the tank closer to anyone than allowed.
inline bool Isolated(Candidate const& candidate, std::vector<Mob> const& mobs, size_t target,
    std::vector<size_t> const& pack, Rules const& rules)
{
    return InReach(candidate, mobs[target], rules) && Crowding(candidate, mobs, target, pack, rules).empty();
}

// Ranged pull openers in order of preference; the tank uses the first it knows and has ready.
// Learn levels from the 5.4.8 client's SpellLevels.dbc. A tank that knows none of them
// (a warrior below 12, a monk below 14) walks in instead: Rules::bodyPull.
struct Opener
{
    uint32_t spell;
    uint8_t level;
    char const* name;
    bool damages;  // it hits, so it also breaks crowd control (a taunt does not)
};

inline std::vector<Opener> const& Openers(uint8_t playerClass)
{
    // Class ids as in SharedDefines.h: warrior 1, paladin 2, death knight 6, monk 10, druid 11.
    static std::vector<Opener> const none;
    static std::vector<Opener> const warrior{{57755, 22, "Heroic Throw", true}, {355, 12, "Taunt", false}};
    static std::vector<Opener> const paladin{{31935, 10, "Avenger's Shield", true}, {62124, 15, "Reckoning", false},
        {20271, 5, "Judgment", true}};
    static std::vector<Opener> const deathKnight{{56222, 58, "Dark Command", false}, {49576, 55, "Death Grip", false},
        {45477, 55, "Icy Touch", true}};
    static std::vector<Opener> const monk{{115546, 14, "Provoke", false}};
    static std::vector<Opener> const druid{{770, 28, "Faerie Fire", false}, {6795, 8, "Growl", false}, {8921, 3, "Moonfire", true}};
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

// A tank's damage cooldowns that still work while it is stunned (spell ids, names checked against the 5.4.8 client's
// Spell.dbc). Before a boss the run waits for one of them to be ready (Rested), since a tank that spent them on the
// last trash pack meets a boss like Ingvar the Plunderer, whose Dark Smash stuns the whole party, without them.
inline std::vector<uint32_t> const& TankCooldowns(uint8_t playerClass)
{
    static std::vector<uint32_t> const none;
    static std::vector<uint32_t> const warrior{871, 12975};          // Shield Wall, Last Stand
    static std::vector<uint32_t> const paladin{31850, 86659, 498};   // Ardent Defender, Guardian of Ancient Kings, Divine Protection
    static std::vector<uint32_t> const deathKnight{48792, 55233};    // Icebound Fortitude, Vampiric Blood
    static std::vector<uint32_t> const monk{115203};                 // Fortifying Brew
    static std::vector<uint32_t> const druid{61336, 22812};          // Survival Instincts, Barkskin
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

// Why Isolated() turns a spot down, for the adapter's debug log; empty if it does not.
inline std::string IsolationProblem(Candidate const& candidate, std::vector<Mob> const& mobs, size_t target,
    std::vector<size_t> const& pack, Rules const& rules)
{
    auto const yards = [](float value) { return std::to_string(int(value + 0.5f)) + " yd"; };
    float const range = Distance2d(candidate.spot, mobs[target].pos);
    float const reach = Reach(candidate.spot, mobs[target]);
    if (candidate.walk.empty())
        return "no walk";
    if (range < rules.minThrow || reach > rules.maxThrow)
        return "range " + yards(range < rules.minThrow ? range : reach);
    if (std::fabs(candidate.spot.z - mobs[target].pos.z) > rules.otherFloor)
        return "other floor";
    std::vector<Point> const onward = rules.bodyPull ? Sample({candidate.spot, mobs[target].pos}) : std::vector<Point>{};
    for (size_t j = 0; j < mobs.size(); ++j)
    {
        bool const inPack = std::find(pack.begin(), pack.end(), j) != pack.end();
        float const need = Need(mobs[j], inPack, rules);
        float const start = Reach(candidate.walk.front(), mobs[j]);
        float const limit = std::min(need, start - 0.5f);
        for (Point const& q : candidate.walk)
            if (std::fabs(q.z - mobs[j].pos.z) <= rules.otherFloor && Reach(q, mobs[j]) < limit)
                return std::string("walk passes ") + (inPack ? "pack unit " : "unit ") + std::to_string(j) + " at " +
                    yards(Reach(q, mobs[j]));
        if (!inPack)
            for (Point const& q : onward)
                if (std::fabs(q.z - mobs[j].pos.z) <= rules.otherFloor && Reach(q, mobs[j]) < need)
                    return "walk-in passes unit " + std::to_string(j) + " at " + yards(Reach(q, mobs[j]));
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
    std::vector<size_t> const order = Targets(mobs, route, rules);
    auto const guarded = [&](std::vector<size_t> const& pack)
    {
        return std::any_of(pack.begin(), pack.end(), [&](size_t j) { return mobs[j].avoid; });
    };
    // Spots are walked on the navmesh, so they are asked for only once per target, and only when needed.
    std::map<uint64_t, std::vector<Candidate>> offered;
    auto const offers = [&](size_t i) -> std::vector<Candidate> const&
    {
        auto found = offered.find(mobs[i].id);
        if (found == offered.end())
            found = offered.emplace(mobs[i].id, guarded(PackOf(mobs, i, rules)) ? std::vector<Candidate>{} : candidates(mobs[i])).first;
        return found->second;
    };

    using Pull = std::pair<Plan, float>;  // a plan and how much of it fights at once
    // One target with its own pack, from its first usable spot. A chained pack larger than a pull is no pull: the
    // Stockade's riot is ten prisoners 6-9 yards apart (staging Dec 13: pulled as one, it killed the party). The loose
    // rules size it by the target's own neighbours; units the party's crowd control holds do not count.
    auto const alone = [&](size_t i, Rules const& with) -> std::optional<Pull>
    {
        std::vector<size_t> const pack = PackOf(mobs, i, with);
        float const weight = Fighting(mobs, pack, i, with);
        if (guarded(pack) || weight > with.maxFighting)
            return std::nullopt;
        for (Candidate const& candidate : offers(i))
            if (!rejected.count({mobs[i].id, candidate.key}) && Isolated(candidate, mobs, i, pack, with) &&
                lineOfSight(candidate.spot, mobs[i]))
            {
                Plan plan = MakePlan(mobs, i, pack, candidate, with);
                plan.loose = with.loose;
                return Pull{plan, weight};
            }
        return std::nullopt;
    };
    // No pack can be pulled on its own. A pack whose spots are all blocked by other allowlisted units is pulled
    // together with them, and the walk then keeps only the closest pull distance from those (Blackfathom Deeps: a
    // shore pack whose only spots in sight pass a Snapclaw on the pool floor, while the Snapclaw can only be reached
    // past that pack; a murloc whose spots pass a Snapclaw on a ledge above the corridor). A unit that is left
    // alone, avoided or not on the list never joins. Only with `rules.joinPacks`: the adapter first waits for a
    // single clean pull (a patrol may walk off, a fight may end) and allows joined pulls only where it would
    // otherwise leave the units alone, so routes that never needed them plan exactly as before (Ragefire Chasm,
    // staging Dec 12: joining at once pulled a hound pack the old wait would have skipped for a clean pull).
    auto const together = [&](size_t i, Rules const& with) -> std::optional<Pull>
    {
        std::vector<size_t> const pack = PackOf(mobs, i, with);
        if (guarded(pack))
            return std::nullopt;
        for (Candidate const& candidate : offers(i))
        {
            if (rejected.count({mobs[i].id, candidate.key}) || !InReach(candidate, mobs[i], with))
                continue;
            std::vector<size_t> joined = pack;
            bool joinable = true;
            for (size_t j : Crowding(candidate, mobs, i, pack, with, true))
            {
                if (std::find(joined.begin(), joined.end(), j) != joined.end())
                    continue;
                if (std::find(pack.begin(), pack.end(), j) != pack.end() || !mobs[j].target)
                {
                    joinable = false;
                    break;
                }
                std::vector<size_t> const other = PackOf(mobs, j, with);
                if (guarded(other))
                {
                    joinable = false;
                    break;
                }
                for (size_t k : other)
                    if (std::find(joined.begin(), joined.end(), k) == joined.end())
                        joined.push_back(k);
            }
            float const weight = joinable ? Fighting(mobs, joined, i, with, true) : 0.0f;
            if (!joinable || joined.size() == pack.size() || weight > with.maxFighting ||
                !Crowding(candidate, mobs, i, joined, with).empty() || !lineOfSight(candidate.spot, mobs[i]))
                continue;
            Plan plan = MakePlan(mobs, i, joined, candidate, with, true);
            plan.joined = true;
            plan.loose = with.loose;
            return Pull{plan, weight};
        }
        return std::nullopt;
    };
    // The first fight along the route that a pass can plan, pulled through whichever of its own units leaves the least
    // fighting at once: the Stockade's facing cell rooms (staging, Dec 13), pulled through one room's Vicious Thug,
    // held only the other room's, and the healer died; pulled through a Petty Criminal, both Thugs were held.
    auto const pass = [&](Rules const& with, bool joining, std::vector<uint64_t>* failed) -> std::optional<Plan>
    {
        auto const attempt = [&](size_t i) { return joining ? together(i, with) : alone(i, with); };
        for (size_t i : order)
        {
            std::optional<Pull> first = attempt(i);
            if (!first)
            {
                if (failed)
                    failed->push_back(mobs[i].id);
                continue;
            }
            Pull best = *first;
            for (uint64_t id : first->first.pack)
                for (size_t k : order)
                    if (k != i && mobs[k].id == id)
                        if (std::optional<Pull> other = attempt(k); other && other->second < best.second - 0.01f)
                            best = *other;
            return best.first;
        }
        return std::nullopt;
    };

    if (std::optional<Plan> plan = pass(rules, false, unplannable))
        return plan;
    if (!rules.joinPacks)
        return std::nullopt;
    if (std::optional<Plan> plan = pass(rules, true, nullptr))
        return plan;
    // Still nothing: tight tunnels (the Deadmines, Wailing Caverns, staging Dec 13) left most packs alone, and the
    // route then met them as unplanned fights, several packs at a time. Loose rules let the walk pass the pulled
    // pack's own units (they come with the pull either way, now a little earlier) and keep from everyone else only
    // their own aggro radius, which is shorter for lower-level units, plus a margin. A pack pulled this way still
    // comes alone.
    Rules loose = rules;
    loose.loose = true;
    if (std::optional<Plan> plan = pass(loose, false, nullptr))
        return plan;
    if (std::optional<Plan> plan = pass(loose, true, nullptr))
        return plan;
    // Last, before units are left alone: the walk keeps from units of known aggro radius only a yard more than that
    // radius. Units left alone beside the route are met later anyway, as unplanned fights.
    if (rules.tightMargin >= rules.aggroMargin)
        return std::nullopt;
    Rules tight = loose;
    tight.aggroMargin = rules.tightMargin;
    std::optional<Plan> plan = pass(tight, false, nullptr);
    if (plan)
        plan->tight = true;
    return plan;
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
    bool braced = true;    // a tank with one of its TankCooldowns ready, or one that knows none of them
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

enum class Rest { Ready, Waiting, Bracing, Stalled };

// Wait for health and the healer's mana before the next pull. A boss gets a higher bar, since
// a boss fight runs longer than a trash pull. After 90 seconds a lower bar is accepted; after
// three minutes without reaching it the adapter pauses. Before a boss the run also waits for the
// tank to have a damage cooldown ready (Bracing), for up to three minutes, then goes without.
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
    {
        bool const braced = std::all_of(party.begin(), party.end(), [](Vitals const& member) { return member.braced; });
        return boss && !braced && waited < std::chrono::seconds(180) ? Rest::Bracing : Rest::Ready;
    }
    return waited >= std::chrono::seconds(180) ? Rest::Stalled : Rest::Waiting;
}
}

#endif
