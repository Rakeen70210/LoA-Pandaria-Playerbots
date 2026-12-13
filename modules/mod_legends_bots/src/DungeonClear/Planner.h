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
    bool bodyPull = false;         // no ranged pull: the tank walks on from the spot to the target
    size_t maxJoined = 5;          // most units in a joined pull (packs that block each other, see Choose)
    bool joinPacks = false;        // allow joined pulls: the adapter sets this only after waiting for a clean pull
    // Loose pulls (see Choose), with the joined ones: the walk may pass the pulled pack's own units down to
    // `packWalk` (they come with the pull either way), and keeps from everyone else their own aggro radius plus
    // `aggroMargin` where the adapter knows it, never more than `isolation`.
    float packWalk = 10.0f;
    float aggroMargin = 4.0f;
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
    auto const make = [&](size_t i, std::vector<size_t> const& pack, Candidate const& candidate)
    {
        Plan plan;
        plan.target = mobs[i].id;
        for (size_t j : pack)
            plan.pack.push_back(mobs[j].id);
        plan.pull = candidate;
        plan.party = Along(candidate.walk, std::max(0.0f, Length(candidate.walk) - rules.partyBack));
        return plan;
    };
    std::map<uint64_t, std::vector<Candidate>> offered;
    for (size_t i : order)
    {
        std::vector<size_t> const pack = PackOf(mobs, i, rules);
        if (!guarded(pack))
            for (Candidate const& candidate : offered[mobs[i].id] = candidates(mobs[i]))
            {
                // A chained pack larger than a joined pull is no pull: the Stockade's riot is ten prisoners 6-9 yards
                // apart (staging Dec 13: pulled as one, it killed the party). The loose rules size it by the target's
                // own neighbours.
                if (pack.size() > rules.maxJoined || rejected.count({mobs[i].id, candidate.key}) ||
                    !Isolated(candidate, mobs, i, pack, rules) || !lineOfSight(candidate.spot, mobs[i]))
                    continue;
                return make(i, pack, candidate);
            }
        if (unplannable)
            unplannable->push_back(mobs[i].id);
    }
    // No pack can be pulled on its own. A pack whose spots are all blocked by other allowlisted units is pulled
    // together with them, and the walk then keeps only the closest pull distance from those (Blackfathom Deeps: a
    // shore pack whose only spots in sight pass a Snapclaw on the pool floor, while the Snapclaw can only be reached
    // past that pack; a murloc whose spots pass a Snapclaw on a ledge above the corridor). A unit that is left
    // alone, avoided or not on the list never joins. Only with `rules.joinPacks`: the adapter first waits for a
    // single clean pull (a patrol may walk off, a fight may end) and allows joined pulls only where it would
    // otherwise leave the units alone, so routes that never needed them plan exactly as before (Ragefire Chasm,
    // staging Dec 12: joining at once pulled a hound pack the old wait would have skipped for a clean pull).
    if (!rules.joinPacks)
        return std::nullopt;
    auto const join = [&](Rules const& with) -> std::optional<Plan>
    {
        for (size_t i : order)
        {
            std::vector<size_t> const pack = PackOf(mobs, i, with);
            if (guarded(pack))
                continue;
            for (Candidate const& candidate : offered[mobs[i].id])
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
                if (!joinable || joined.size() == pack.size() || joined.size() > with.maxJoined ||
                    !Crowding(candidate, mobs, i, joined, with).empty() || !lineOfSight(candidate.spot, mobs[i]))
                    continue;
                Plan plan = make(i, joined, candidate);
                plan.joined = true;
                plan.loose = with.loose;
                return plan;
            }
        }
        return std::nullopt;
    };
    if (std::optional<Plan> plan = join(rules))
        return plan;
    // Still nothing: tight tunnels (the Deadmines, Wailing Caverns, staging Dec 13) left most packs alone, and the
    // route then met them as unplanned fights, several packs at a time. Loose rules let the walk pass the pulled
    // pack's own units (they come with the pull either way, now a little earlier) and keep from everyone else only
    // their own aggro radius, which is shorter for lower-level units, plus a margin. A pack pulled this way still
    // comes alone.
    Rules loose = rules;
    loose.loose = true;
    for (size_t i : order)
    {
        std::vector<size_t> const pack = PackOf(mobs, i, loose);
        if (guarded(pack) || pack.size() > loose.maxJoined)
            continue;
        for (Candidate const& candidate : offered[mobs[i].id])
        {
            if (rejected.count({mobs[i].id, candidate.key}) || !Isolated(candidate, mobs, i, pack, loose) ||
                !lineOfSight(candidate.spot, mobs[i]))
                continue;
            Plan plan = make(i, pack, candidate);
            plan.loose = true;
            return plan;
        }
    }
    return join(loose);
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
