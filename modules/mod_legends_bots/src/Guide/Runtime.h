#ifndef LOA_LEGENDS_GUIDE_RUNTIME_H
#define LOA_LEGENDS_GUIDE_RUNTIME_H

#include "Progress.h"
#include "Creature.h"
#include "Group.h"
#include "MoveSpline.h"
#include "MoveSplineInit.h"
#include "ObjectAccessor.h"
#include "PathGenerator.h"
#include "Player.h"
#include "WorldSession.h"

#include <optional>
#include <vector>

namespace LegendsBots::Guide
{
// First pilot: a single local, unphased spawn verified in LoA world data.
inline constexpr float Range = 60.0f;
inline constexpr float Arrival = 5.0f;

inline Creature* FindDestination(Player& owner)
{
    if (owner.GetMapId() != 0 || owner.GetPhaseMask() != 1)
        return nullptr;
    Creature* npc = owner.FindNearestCreature(295, Range);
    return npc && npc->GetSpawnId() == 177592 && npc->GetPhaseMask() == 1 ? npc : nullptr;
}

inline bool Grounded(Player const& player)
{
    return player.IsInWorld() && player.IsAlive() && !player.IsBeingTeleported() && !player.GetTransport() && !player.IsOnVehicle() &&
        !player.IsInWater() && !player.IsFlying() && !player.IsFalling() && !player.IsMounted();
}

struct Session
{
    Session(Player& owner, Player& bot, Creature const& destination, uint64 generation, Progress::Clock::time_point now) :
        Bot(bot.GetGUID()), GroupId(owner.GetGroup()->GetGUID()), Destination(destination.GetGUID()), Generation(generation), Policy(now)
    {
        for (auto const& slot : owner.GetGroup()->GetMemberSlots())
            Members.push_back(slot.guid);
    }

    bool Authorized(Player& owner, Player& bot) const
    {
        Group* group = owner.GetGroup();
        if (!group || group != bot.GetGroup() || group->GetGUID() != GroupId || group->GetLeaderGUID() != owner.GetGUID() ||
            group->GetMembersCount() != Members.size() || !Grounded(owner) || !Grounded(bot) ||
            owner.GetMap() != bot.GetMap() || owner.GetMapId() != 0 || owner.GetPhaseMask() != 1 || bot.GetPhaseMask() != 1)
            return false;
        for (ObjectGuid guid : Members)
            if (!group->IsMember(guid))
                return false;
        return true;
    }

    void StopMovement(Player& bot)
    {
        if (Spline && *Spline == bot.movespline->GetId() && !bot.movespline->Finalized())
            bot.StopMoving();
        Spline.reset();
    }

    Progress::Decision Update(Player& owner, Player& bot, Progress::Clock::time_point now)
    {
        using Decision = Progress::Decision;
        Creature* npc = Authorized(owner, bot) ? ObjectAccessor::GetCreature(owner, Destination) : nullptr;
        if (!npc || !npc->IsAlive() || npc->GetPhaseMask() != 1)
            return Decision::Stop;
        bool const combat = owner.IsInCombat() || bot.IsInCombat();
        if (Spline && *Spline != bot.movespline->GetId() && Last == Decision::Move && !combat)
        {
            StopReason = "Guide stopped: another movement request took over.";
            return Decision::Stop;
        }
        float const distance = bot.GetDistance(npc);
        Last = Policy.Update(now, {true, combat, true, distance <= Arrival && bot.IsWithinLOSInMap(npc),
            owner.GetDistance(&bot), distance});
        if (Last != Decision::Move)
        {
            StopMovement(bot);
            if (Last == Decision::Stop)
                StopReason = "Guide stopped: no progress or time limit reached.";
            return Last;
        }
        if (Spline && !bot.movespline->Finalized())
            return Last;
        PathGenerator path(&bot);
        if (!path.CalculatePath(npc->GetPositionX(), npc->GetPositionY(), npc->GetPositionZ()) ||
            path.GetPathType() != PATHFIND_NORMAL || !path.HasGroundOnlyCorridor() || path.GetPath().size() < 2 ||
            (path.GetActualEndPosition() - path.GetEndPosition()).squaredLength() > 4.0f || path.getPathLength() > 100.0f)
        {
            StopReason = "Guide stopped: no safe navmesh path to the inn.";
            return Decision::Stop;
        }
        Movement::MoveSplineInit init(&bot);
        init.MovebyPath(path.GetPath());
        init.SetWalk(true);
        if (!init.Launch())
            return Decision::Stop;
        Spline = bot.movespline->GetId();
        return Last;
    }

    ObjectGuid Bot;
    ObjectGuid GroupId;
    ObjectGuid Destination;
    uint64 Generation;
    std::vector<ObjectGuid> Members;
    Progress Policy;
    Progress::Decision Last = Progress::Decision::Move;
    std::optional<uint32> Spline;
    bool RestoreFollow = false;
    char const* StopReason = "Guide stopped: the route or party conditions changed.";
};
}

#endif
