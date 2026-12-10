#ifndef LOA_LEGENDS_DUNGEON_CLEAR_RUNTIME_H
#define LOA_LEGENDS_DUNGEON_CLEAR_RUNTIME_H

// Tank-led Dungeon Clear: the party leader starts it; a bot tank the leader controls
// walks an allowlisted route, picks the next isolated pack, pulls it from range and
// leaves the fight to the bots' own combat strategies. Everything runs on the world
// thread (WorldScript::OnUpdate, after map updates) and keeps only GUIDs between ticks.

#include "Planner.h"
#include "Route.h"

#include "Chat.h"
#include "Config.h"
#include "Creature.h"
#include "Group.h"
#include "InstanceScript.h"
#include "Log.h"
#include "Map.h"
#include "MoveSpline.h"
#include "MoveSplineInit.h"
#include "ObjectAccessor.h"
#include "PathGenerator.h"
#include "Player.h"
#include "PlayerbotSpec.h"
#include "Playerbots.h"
#include "SpellHistory.h"
#include "WorldSession.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace LegendsBots::DungeonClear
{
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

inline Point At(WorldObject const& object)
{
    return {object.GetPositionX(), object.GetPositionY(), object.GetPositionZ()};
}

// Ranged pulls: the first known and ready spell is used.
inline std::vector<uint32> PullSpells(uint8 playerClass)
{
    switch (playerClass)
    {
        case CLASS_WARRIOR:      return {57755, 355};    // Heroic Throw, Taunt
        case CLASS_PALADIN:      return {62124, 31935};  // Reckoning, Avenger's Shield
        case CLASS_DEATH_KNIGHT: return {56222};         // Dark Command
        case CLASS_DRUID:        return {6795, 770};     // Growl, Faerie Fire
        case CLASS_MONK:         return {115546};        // Provoke
        default:                 return {};
    }
}

inline bool KnowsPull(Player& tank)
{
    for (uint32 spell : PullSpells(tank.GetClass()))
        if (tank.HasSpell(spell))
            return true;
    return false;
}

// A walkable ground path on the navmesh, or nothing.
inline std::optional<std::vector<Point>> Walk(Unit& unit, Point const& from, Point const& to, float maxLength)
{
    PathGenerator path(&unit);
    path.CalculatePath(from.x, from.y, from.z, to.x, to.y, to.z);
    if (path.GetPathType() != PATHFIND_NORMAL || path.GetPath().size() < 2 || !path.HasGroundOnlyCorridor() ||
        (path.GetActualEndPosition() - path.GetEndPosition()).squaredLength() > 4.0f || path.getPathLength() > maxLength)
        return std::nullopt;
    std::vector<Point> points;
    for (auto const& p : path.GetPath())
        points.push_back({p.x, p.y, p.z});
    return points;
}

class Runtime
{
public:
    enum class State { Rest, Plan, Approach, Pull, Fight, Recover, Travel, BossSetup, BossWait, Paused };

    void Configure(bool enabled)
    {
        Enabled = enabled && sConfigMgr->GetBoolDefault("LegendsBots.DungeonClear", false);
        if (!Enabled)
            while (!Sessions.empty())
                End(Sessions.begin()->second, "Dungeon Clear was disabled.");
        TC_LOG_INFO("server.loading", "mod_legends_bots: Dungeon Clear %s", Enabled ? "enabled" : "disabled");
    }

    bool Command(ChatHandler& chat, std::string_view verb)
    {
        Player* leader = chat.GetSession()->GetPlayer();
        if (!Enabled || !sPlayerbotAIConfig->enabled || !leader || leader->GetSession()->IsBot() || GET_PLAYERBOT_AI(leader))
            return Reply(chat, "Legends Dungeon Clear is unavailable.");
        auto it = Sessions.find(leader->GetGUID());
        if (verb == "start")
            return it != Sessions.end() ? Reply(chat, "Dungeon Clear is already running. Use status, pause, resume or stop.") :
                Start(chat, *leader);
        if (verb == "status")
            return Reply(chat, it == Sessions.end() ? std::string("Dungeon Clear is not running.") : Status(it->second));
        if (verb == "stop")
        {
            if (it == Sessions.end())
                return Reply(chat, "Dungeon Clear is not running.");
            End(it->second, "Dungeon Clear stopped. Your bots follow you again.");
            return true;
        }
        if (verb == "pause")
        {
            if (it == Sessions.end())
                return Reply(chat, "Dungeon Clear is not running.");
            if (it->second.state != State::Paused)
                Pause(it->second, "Paused by the leader.");
            return true;
        }
        if (verb == "resume")
            return it == Sessions.end() ? Reply(chat, "Dungeon Clear is not running.") : Resume(chat, it->second, *leader);
        return Reply(chat, "Usage: .legends dungeon start|status|pause|resume|stop");
    }

    void Update()
    {
        if (Sessions.empty())
            return;
        auto const now = Clock::now();
        if (now < NextTick)
            return;
        NextTick = now + 250ms;
        for (auto it = Sessions.begin(); it != Sessions.end(); )
        {
            Session& session = (it++)->second;  // End() erases the current element only
            Tick(session, now);
        }
    }

    void Logout(Player& player)
    {
        for (auto it = Sessions.begin(); it != Sessions.end(); )
        {
            Session& session = (it++)->second;
            if (session.leader == player.GetGUID() || session.Find(player.GetGUID()))
                End(session, "Dungeon Clear stopped: " + player.GetName() + " logged out.");
        }
    }

private:
    struct Member
    {
        ObjectGuid guid;
        std::string name;
        bool bot = false;
        bool tank = false;
        bool healer = false;
        bool hadFollow = false;
        bool hadStay = false;
        bool controlled = false;
        std::optional<uint32> spline;
        std::optional<Point> destination;
        uint8 failures = 0;
        std::optional<Point> formationBase;  // cached navmesh-checked formation offset
        Point formation;
        Clock::time_point nextSupport;
        float bestDistance = 0.0f;           // movement progress toward `destination`
        Clock::time_point progressAt;
    };

    struct Session
    {
        ObjectGuid leader;
        ObjectGuid group;
        uint32 mapId = 0;
        uint32 instanceId = 0;
        Route const* route = nullptr;
        size_t segment = 0;
        std::vector<std::vector<Point>> paths;
        std::vector<Member> members;
        State state = State::Rest;
        Clock::time_point since;
        Clock::time_point lastCombat;
        Clock::time_point nextPlan;
        Clock::time_point nextNotice;
        Clock::time_point nextCast;
        Clock::time_point absentSince;
        bool absent = false;
        std::optional<Clock::time_point> noPlanSince;
        std::optional<size_t> travelLeg;
        std::optional<Point> safe;  // last spot the planner cleared for the tank; the party regroups here
        std::optional<Plan> plan;
        ObjectGuid pullTarget;
        uint32 pullKey = 0;
        uint8 approachFailures = 0;  // pull spots in a row the tank could not reach or pull from
        std::optional<Clock::time_point> firstCast;
        bool plannedFight = false;
        uint32 pulls = 0;
        uint32 unplanned = 0;
        Rejected rejected;
        std::set<uint64> skipped;
        std::vector<std::string> skippedNames;
        std::map<uint64, uint32> noSpotRounds;
        std::string waiting;
        std::string pauseReason;

        Member* Find(ObjectGuid guid)
        {
            for (Member& member : members)
                if (member.guid == guid)
                    return &member;
            return nullptr;
        }

        Member* Tank()
        {
            for (Member& member : members)
                if (member.tank)
                    return &member;
            return nullptr;
        }

        Segment const& Current() const { return route->segments[segment]; }
    };

    static bool Reply(ChatHandler& chat, std::string const& message)
    {
        chat.SendSysMessage(message.c_str());
        return true;
    }

    static void Tell(Session const& session, std::string const& message)
    {
        if (Player* leader = ObjectAccessor::FindConnectedPlayer(session.leader))
            if (WorldSession* client = leader->GetSession())
                ChatHandler(client).PSendSysMessage("Dungeon Clear: %s", message.c_str());
        TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: %s", session.leader.ToString().c_str(), message.c_str());
    }

    static char const* Name(State state)
    {
        switch (state)
        {
            case State::Rest: return "resting";
            case State::Plan: return "choosing the next pull";
            case State::Approach: return "moving into position";
            case State::Pull: return "pulling";
            case State::Fight: return "fighting";
            case State::Recover: return "recovering";
            case State::Travel: return "moving on";
            case State::BossSetup: return "taking boss positions";
            case State::BossWait: return "waiting for the boss to come into reach";
            case State::Paused: return "paused";
        }
        return "unknown";
    }

    static bool NormalParty(Group const* group)
    {
        return group && !group->isRaidGroup() && !group->isBGGroup() && !group->isBFGroup() && !group->isLFGGroup();
    }

    bool Start(ChatHandler& chat, Player& leader)
    {
        if (Sessions.size() >= 4)
            return Reply(chat, "Dungeon Clear is busy; try again later.");
        Group* group = leader.GetGroup();
        if (!NormalParty(group) || !group->IsLeader(leader.GetGUID()))
            return Reply(chat, "Dungeon Clear needs you to lead a normal party (not a raid, battleground or dungeon finder group).");
        Map* map = leader.GetMap();
        Route const* route = map ? FindRoute(map->GetId(), map->GetDifficulty()) : nullptr;
        if (!route || !map->IsDungeon())
        {
            std::string supported;
            for (Route const& entry : Routes())
                supported += (supported.empty() ? "" : "; ") + std::string(entry.name);
            return Reply(chat, "This dungeon or difficulty is not supported. Supported: " + supported + ".");
        }

        Session session;
        session.leader = leader.GetGUID();
        session.group = group->GetGUID();
        session.mapId = map->GetId();
        session.instanceId = map->GetInstanceId();
        session.route = route;
        Player* tank = nullptr;
        bool healer = false;
        for (auto const& slot : group->GetMemberSlots())
        {
            Player* player = ObjectAccessor::FindPlayer(slot.guid);
            if (!player || player->GetMap() != map || player->IsBeingTeleported())
                return Reply(chat, "Everyone in the party must be inside this dungeon.");
            if (!player->IsAlive() || player->IsInCombat())
                return Reply(chat, "Everyone must be alive and out of combat to start.");
            if (player->GetLevel() < route->minLevel)
                return Reply(chat, player->GetName() + " is below level " + std::to_string(route->minLevel) + " for this route.");
            Member member;
            member.guid = player->GetGUID();
            member.name = player->GetName();
            PlayerbotAI* ai = GET_PLAYERBOT_AI(player);
            member.bot = player->GetSession() && player->GetSession()->IsBot() && ai;
            if (member.bot && ai->GetMaster() != &leader)
                return Reply(chat, player->GetName() + " is a bot you do not control.");
            member.healer = PlayerBotSpec::IsHeal(player, true);
            healer |= member.healer;
            if (member.bot && PlayerBotSpec::IsTank(player, true))
            {
                if (tank)
                    return Reply(chat, "Dungeon Clear needs exactly one bot tank.");
                tank = player;
                member.tank = true;
            }
            session.members.push_back(member);
        }
        if (!tank)
            return Reply(chat, "Dungeon Clear needs a bot tank that you control.");
        if (!KnowsPull(*tank))
            return Reply(chat, tank->GetName() + " has no ranged pull this pilot supports.");
        if (!healer)
            return Reply(chat, "Dungeon Clear needs a healer in the party.");

        // Fill in walkable points between route anchors; refuse if the geometry check fails.
        for (Segment const& segment : route->segments)
        {
            std::vector<Point> path;
            for (size_t i = 0; i + 1 < segment.anchors.size(); ++i)
            {
                auto leg = Walk(*tank, segment.anchors[i], segment.anchors[i + 1], 400.0f);
                if (!leg)
                    return Reply(chat, std::string("The route check failed in ") + segment.name + ". Dungeon Clear did not start.");
                path.insert(path.end(), path.empty() ? leg->begin() : leg->begin() + 1, leg->end());
            }
            session.paths.push_back(Sample(path));
        }
        session.segment = Locate(session, At(*tank), 0, *map);
        if (session.segment >= route->segments.size())
            return Reply(chat, "Nothing is left to clear on this route.");
        if (!OnRoute(session, At(*tank)))
            return Reply(chat, "Bring the party onto the supported route first (the dungeon entrance works).");

        auto inserted = Sessions.emplace(session.leader, std::move(session));
        Session& active = inserted.first->second;
        Control(active);
        active.safe = At(*tank);
        Enter(active, State::Rest);
        Tell(active, std::string("started on ") + route->name + ". " + tank->GetName() + " leads, starting with " +
            active.Current().name + ". Use .legends dungeon status, pause, resume or stop.");
        return true;
    }

    // The section nearest the party at or after `from`, never past a boss that is still alive.
    size_t Locate(Session& session, Point const& at, size_t from, Map& map)
    {
        size_t best = from;
        float bestDistance = -1.0f;
        for (size_t i = from; i < session.route->segments.size(); ++i)
        {
            Segment const& segment = session.route->segments[i];
            bool const gate = segment.kind == SegmentKind::Boss && FindBoss(map, segment.boss) && FindBoss(map, segment.boss)->IsAlive();
            std::vector<Point> const& points = session.paths[i];
            float distance = segment.kind == SegmentKind::Boss ? Distance2d(at, segment.tankSpot) :
                points.empty() ? -1.0f : Distance2d(at, points[Nearest(points, at)]);
            if (distance >= 0.0f && (bestDistance < 0.0f || distance < bestDistance - 1.0f))
            {
                best = i;
                bestDistance = distance;
            }
            if (gate)
                break;
        }
        return best;
    }

    bool OnRoute(Session& session, Point const& at)
    {
        Segment const& segment = session.Current();
        if (segment.kind == SegmentKind::Boss)
            return Distance2d(at, segment.tankSpot) <= 60.0f;
        std::vector<Point> const& points = session.paths[session.segment];
        return !points.empty() && Distance2d(at, points[Nearest(points, at)]) <= 40.0f;
    }

    bool Resume(ChatHandler& chat, Session& session, Player& leader)
    {
        if (session.state != State::Paused)
            return Reply(chat, "Dungeon Clear is not paused.");
        std::string reason;
        if (!Structural(session, &leader, reason))
        {
            End(session, reason);
            return true;
        }
        for (Member const& member : session.members)
        {
            Player* player = ObjectAccessor::FindPlayer(member.guid);
            if (!player || player->GetMap() != leader.GetMap() || player->IsBeingTeleported())
                return Reply(chat, member.name + " must be inside the dungeon to resume.");
            if (!player->IsAlive())
                return Reply(chat, member.name + " must be alive to resume.");
            if (player->IsInCombat())
                return Reply(chat, "Finish the fight before resuming.");
        }
        Player* tank = Bot(session.Tank());
        if (!tank)
            return Reply(chat, "The tank is unavailable.");
        session.segment = Locate(session, At(*tank), session.segment, *leader.GetMap());
        if (!OnRoute(session, At(*tank)))
            return Reply(chat, "Bring the party back onto the route (near " + std::string(session.Current().name) + ") to resume.");
        Control(session);
        session.safe = At(*tank);
        session.approachFailures = 0;
        session.pauseReason.clear();
        session.noPlanSince.reset();
        Enter(session, State::Rest);
        Tell(session, std::string("resumed in ") + session.Current().name + ".");
        return true;
    }

    std::string Status(Session& session)
    {
        std::ostringstream out;
        out << "Dungeon Clear: " << session.route->name << ". Section " << (session.segment + 1) << "/"
            << session.route->segments.size() << " (" << session.Current().name << "), " << Name(session.state);
        if (session.state == State::Paused && !session.pauseReason.empty())
            out << ": " << session.pauseReason;
        else if (!session.waiting.empty())
            out << " (" << session.waiting << ")";
        out << ". Pulls " << session.pulls << ", unplanned fights " << session.unplanned;
        if (!session.skippedNames.empty())
        {
            out << ", left alone:";
            for (std::string const& name : session.skippedNames)
                out << " " << name;
        }
        out << ".";
        return out.str();
    }

    // Structure checks: failing any of these ends the session.
    bool Structural(Session& session, Player* leader, std::string& reason)
    {
        if (!leader || !leader->IsInWorld() || !leader->GetSession())
        {
            reason = "Dungeon Clear stopped: the leader is offline.";
            return false;
        }
        Group* group = leader->GetGroup();
        if (!group || group->GetGUID() != session.group || !group->IsLeader(session.leader) || !NormalParty(group) ||
            group->GetMembersCount() != session.members.size())
        {
            reason = "Dungeon Clear stopped: the party or its leader changed.";
            return false;
        }
        for (Member const& member : session.members)
        {
            Player* player = ObjectAccessor::FindConnectedPlayer(member.guid);
            if (!group->IsMember(member.guid) || !player)
            {
                reason = "Dungeon Clear stopped: " + member.name + " left or went offline.";
                return false;
            }
            if (member.bot)
            {
                PlayerbotAI* ai = GET_PLAYERBOT_AI(player);
                if (!ai || ai->GetMaster() != leader)
                {
                    reason = "Dungeon Clear stopped: you no longer control " + member.name + ".";
                    return false;
                }
            }
        }
        if (leader->IsInWorld() && !leader->IsBeingTeleported() && leader->GetMap()->GetId() == session.mapId &&
            leader->GetMap()->GetInstanceId() != session.instanceId)
        {
            reason = "Dungeon Clear stopped: this is a different instance.";
            return false;
        }
        return true;
    }

    Player* Bot(Member const* member)
    {
        return member ? ObjectAccessor::FindPlayer(member->guid) : nullptr;
    }

    Map* InstanceOf(Session const& session)
    {
        Player* leader = ObjectAccessor::FindPlayer(session.leader);
        Map* map = leader ? leader->GetMap() : nullptr;
        return map && map->GetId() == session.mapId && map->GetInstanceId() == session.instanceId ? map : nullptr;
    }

    // Suspend the bots' own following while Dungeon Clear moves them; restored on pause and end.
    void Control(Session& session)
    {
        for (Member& member : session.members)
        {
            Player* player = member.bot ? Bot(&member) : nullptr;
            PlayerbotAI* ai = player ? GET_PLAYERBOT_AI(player) : nullptr;
            if (!ai || member.controlled)
                continue;
            member.hadFollow = ai->HasStrategy("follow", BOT_STATE_NON_COMBAT);
            member.hadStay = ai->HasStrategy("stay", BOT_STATE_NON_COMBAT);
            if (member.hadFollow)
                ai->ChangeStrategy("-follow", BOT_STATE_NON_COMBAT);
            if (member.hadStay)
                ai->ChangeStrategy("-stay", BOT_STATE_NON_COMBAT);
            member.controlled = true;
            member.failures = 0;
        }
    }

    void Release(Session& session)
    {
        for (Member& member : session.members)
        {
            Player* player = member.bot ? Bot(&member) : nullptr;
            if (player)
                Halt(*player, member);
            PlayerbotAI* ai = player ? GET_PLAYERBOT_AI(player) : nullptr;
            if (ai && member.controlled)
            {
                if (member.hadFollow && !ai->HasStrategy("follow", BOT_STATE_NON_COMBAT))
                    ai->ChangeStrategy("+follow", BOT_STATE_NON_COMBAT);
                if (member.hadStay && !ai->HasStrategy("stay", BOT_STATE_NON_COMBAT))
                    ai->ChangeStrategy("+stay", BOT_STATE_NON_COMBAT);
            }
            member.controlled = false;
            member.destination.reset();
        }
    }

    // Someone gave a controlled bot a follow or stay order: hand control back.
    bool TakenOver(Session& session, std::string& reason)
    {
        for (Member const& member : session.members)
        {
            Player* player = member.controlled ? Bot(&member) : nullptr;
            PlayerbotAI* ai = player ? GET_PLAYERBOT_AI(player) : nullptr;
            if (ai && (ai->HasStrategy("follow", BOT_STATE_NON_COMBAT) || ai->HasStrategy("stay", BOT_STATE_NON_COMBAT)))
            {
                reason = member.name + " was given a follow or stay order, so you have control.";
                return true;
            }
        }
        return false;
    }

    void Pause(Session& session, std::string const& reason)
    {
        Release(session);
        session.pauseReason = reason;
        Enter(session, State::Paused);
        Tell(session, "paused. " + reason + " Use .legends dungeon resume when ready, or stop.");
    }

    void End(Session& session, std::string const& message)
    {
        Release(session);
        Tell(session, message);
        ObjectGuid const leader = session.leader;  // erasing invalidates `session`
        Sessions.erase(leader);
    }

    static void Enter(Session& session, State state)
    {
        session.state = state;
        session.since = Clock::now();
        session.waiting.clear();
        session.firstCast.reset();
        session.travelLeg.reset();
    }

    static void Halt(Player& bot, Member& member)
    {
        if (member.spline && *member.spline == bot.movespline->GetId() && !bot.movespline->Finalized())
            bot.StopMoving();
        member.spline.reset();
    }

    void HaltAll(Session& session)
    {
        for (Member& member : session.members)
        {
            if (Player* player = member.bot ? Bot(&member) : nullptr)
                Halt(*player, member);
            member.destination.reset();
        }
    }

    enum class Move { Arrived, Moving, Failed };

    // Run a bot to a point over the navmesh; safe to call every tick.
    Move MoveTo(Player& bot, Member& member, Point const& destination, float tolerance = 2.5f,
        std::vector<Point> const* walk = nullptr)
    {
        auto const now = Clock::now();
        float const remaining = Distance(At(bot), destination);
        if (!member.destination || Distance(*member.destination, destination) > 0.5f)
        {
            Halt(bot, member);
            member.destination = destination;
            member.failures = 0;
            member.bestDistance = remaining;
            member.progressAt = now;
        }
        if (remaining <= tolerance)
        {
            member.spline.reset();
            return Move::Arrived;
        }
        if (remaining < member.bestDistance - 1.0f)
        {
            member.bestDistance = remaining;
            member.progressAt = now;
        }
        else if (now - member.progressAt > 30s)
            return Move::Failed;  // rooted, stunned or kept off its path
        if (member.spline && *member.spline == bot.movespline->GetId() && !bot.movespline->Finalized())
            return Move::Moving;
        if (!bot.IsAlive() || bot.HasUnitState(UNIT_STATE_ROOT | UNIT_STATE_STUNNED) || bot.IsNonMeleeSpellCasted(false))
            return Move::Moving;
        if (member.spline && ++member.failures > 3)
            return Move::Failed;
        std::optional<std::vector<Point>> path;
        if (walk && !member.spline)
            path = *walk;
        else
            path = Walk(bot, At(bot), destination, 250.0f);
        if (!path)
            return ++member.failures > 3 ? Move::Failed : Move::Moving;
        Movement::PointsArray points;
        points.push_back(G3D::Vector3(bot.GetPositionX(), bot.GetPositionY(), bot.GetPositionZ()));
        for (size_t i = 1; i < path->size(); ++i)
            points.push_back(G3D::Vector3((*path)[i].x, (*path)[i].y, (*path)[i].z));
        if (bot.GetStandState() != UNIT_STAND_STATE_STAND)
            bot.SetStandState(UNIT_STAND_STATE_STAND);
        Movement::MoveSplineInit init(&bot);
        init.MovebyPath(points);
        init.SetWalk(false);
        init.Launch();
        member.spline = bot.movespline->GetId();
        return Move::Moving;
    }

    // Offsets so the party does not stand in one spot; each is checked against the navmesh once.
    Point Formation(Player& bot, Member& member, Point const& spot, size_t slot)
    {
        if (member.formationBase && Distance(*member.formationBase, spot) < 0.1f)
            return member.formation;
        static float const offsets[][2] = {{0.0f, 0.0f}, {-2.0f, 2.0f}, {2.0f, -2.0f}, {2.0f, 2.0f}, {-2.0f, -2.0f}};
        float const* offset = offsets[slot % 5];
        Point const shifted{spot.x + offset[0], spot.y + offset[1], spot.z};
        std::optional<std::vector<Point>> step = slot ? Walk(bot, spot, shifted, 8.0f) : std::nullopt;
        member.formationBase = spot;
        member.formation = step ? step->back() : spot;
        return member.formation;
    }

    // Move every bot except the tank toward a spot; humans are waited for, not moved.
    bool Gather(Session& session, Point const& spot, bool& failed)
    {
        bool arrived = true;
        size_t slot = 0;
        for (Member& member : session.members)
        {
            if (member.tank || !member.bot)
                continue;
            Player* player = Bot(&member);
            if (!player || !player->IsAlive())
                continue;
            Move const move = MoveTo(*player, member, Formation(*player, member, spot, slot++), 3.0f);
            arrived &= move == Move::Arrived;
            failed |= move == Move::Failed;
        }
        return arrived;
    }

    // Humans (the leader and any others) must be near before a pull.
    bool HumansNear(Session& session, Point const& spot, std::string& who)
    {
        for (Member const& member : session.members)
        {
            if (member.bot)
                continue;
            Player* player = ObjectAccessor::FindPlayer(member.guid);
            if (!player || !player->IsAlive() || Distance(At(*player), spot) > 40.0f)
            {
                who = member.name;
                return false;
            }
        }
        return true;
    }

    std::vector<Vitals> Party(Session& session)
    {
        std::vector<Vitals> party;
        for (Member const& member : session.members)
        {
            Player* player = ObjectAccessor::FindPlayer(member.guid);
            Vitals vitals;
            vitals.tank = member.tank;
            vitals.healer = member.healer;
            vitals.alive = player && player->IsAlive();
            if (player)
            {
                vitals.health = player->GetHealthPct();
                vitals.mana = player->GetMaxPower(POWER_MANA) > 0 && player->GetPowerType() == POWER_MANA ?
                    player->GetPowerPct(POWER_MANA) : -1.0f;
                vitals.sitting = player->GetStandState() == UNIT_STAND_STATE_SIT;
            }
            party.push_back(vitals);
        }
        return party;
    }

    bool InCombat(Session& session)
    {
        for (Member const& member : session.members)
            if (Player* player = ObjectAccessor::FindPlayer(member.guid))
                if (player->IsAlive() && player->IsInCombat())
                    return true;
        return false;
    }

    // Who is fighting whom, for the staging log.
    std::string Attackers(Session& session)
    {
        std::ostringstream out;
        for (Member const& member : session.members)
            if (Player* player = ObjectAccessor::FindPlayer(member.guid))
            {
                out << member.name << "(" << int(player->GetPositionX()) << "," << int(player->GetPositionY()) << ")";
                for (Unit* attacker : player->getAttackers())
                    if (Creature* creature = attacker->ToCreature())
                        out << " <- " << creature->GetName() << "/" << creature->GetSpawnId() << "(" << int(creature->GetPositionX())
                            << "," << int(creature->GetPositionY()) << ")";
                out << "; ";
            }
        return out.str();
    }

    // Hostile spawned units on the current part of the instance.
    std::vector<Mob> Collect(Session& session, Player& tank, std::map<uint64, Creature*>& handles)
    {
        Segment const& segment = session.Current();
        std::vector<Mob> mobs;
        for (auto const& entry : tank.GetMap()->GetCreatureBySpawnIdStore())
        {
            Creature* creature = entry.second;
            if (!creature || !creature->IsInWorld() || !creature->IsAlive() || creature->IsInCombat() ||
                creature->HasReactState(REACT_PASSIVE) || tank.GetDistance2d(creature) > 160.0f ||
                !creature->IsHostileTo(&tank) || !tank.IsValidAttackTarget(creature, nullptr, nullptr, true))
                continue;
            uint64 const id = creature->GetGUID().GetRawValue();
            if (session.skipped.count(id))
                continue;
            Mob mob;
            mob.id = id;
            mob.pos = At(*creature);
            mob.target = std::find(segment.entries.begin(), segment.entries.end(), creature->GetEntry()) != segment.entries.end();
            mob.avoid = std::find(segment.avoid.begin(), segment.avoid.end(), creature->GetEntry()) != segment.avoid.end();
            mobs.push_back(mob);
            handles[id] = creature;
        }
        return mobs;
    }

    Rules RulesFor(Segment const& segment)
    {
        Rules rules;
        rules.corridor = segment.corridor;
        return rules;
    }

    // Spots on the route in pull range, then spots straight back toward the tank.
    std::vector<Candidate> Spots(Session& session, Player& tank, Mob const& mob, Rules const& rules)
    {
        std::vector<Point> const& route = session.paths[session.segment];
        Point const from = At(tank);
        std::vector<std::pair<float, Candidate>> spots;
        for (size_t k = 0; k < route.size(); ++k)
        {
            float const range = Distance2d(route[k], mob.pos);
            if (range >= rules.minThrow + 0.5f && range <= rules.maxThrow - 0.5f && std::fabs(route[k].z - mob.pos.z) <= 6.0f)
            {
                Candidate candidate;
                candidate.key = uint32(k);
                candidate.spot = route[k];
                spots.emplace_back(Distance2d(from, route[k]), candidate);
            }
        }
        float const away = Distance2d(from, mob.pos);
        if (away > 1.0f)
            for (float radius : {26.0f, 23.0f})
            {
                Point spot{mob.pos.x + (from.x - mob.pos.x) / away * radius, mob.pos.y + (from.y - mob.pos.y) / away * radius, mob.pos.z};
                spot.z = tank.GetMap()->GetHeight(tank.GetPhaseMask(), spot.x, spot.y, spot.z + 4.0f);
                if (spot.z > INVALID_HEIGHT)
                {
                    Candidate candidate;
                    candidate.key = 100000u + uint32(radius);
                    candidate.spot = spot;
                    spots.emplace_back(Distance2d(from, spot), candidate);
                }
            }
        std::stable_sort(spots.begin(), spots.end(), [](auto const& a, auto const& b) { return a.first < b.first; });
        std::vector<Candidate> candidates;
        for (auto& entry : spots)
        {
            if (candidates.size() >= 12)
                break;
            Candidate& candidate = entry.second;
            float const straight = Distance(from, candidate.spot);
            std::optional<std::vector<Point>> walk = straight < 1.0f ? std::optional<std::vector<Point>>(std::vector<Point>{from, from}) :
                Walk(tank, from, candidate.spot, straight * 2.0f + 15.0f);
            if (!walk)
                continue;
            candidate.spot = walk->back();
            candidate.walk = Sample(*walk);
            candidates.push_back(std::move(candidate));
        }
        return candidates;
    }

    void NextSegment(Session& session)
    {
        session.rejected.clear();
        session.noSpotRounds.clear();
        session.noPlanSince.reset();
        session.plan.reset();
        if (++session.segment >= session.route->segments.size())
        {
            End(session, std::string("finished ") + session.route->name + ". Pulls: " + std::to_string(session.pulls) +
                ". Your bots follow you again.");
            return;
        }
        Tell(session, std::string("moving on to ") + session.Current().name + ".");
        Enter(session, State::Plan);
    }

    void Tick(Session& session, Clock::time_point now)
    {
        Player* leader = ObjectAccessor::FindConnectedPlayer(session.leader);
        std::string reason;
        if (!Structural(session, leader, reason))
        {
            End(session, reason);
            return;
        }
        if (session.state == State::Paused)
        {
            if (now - session.since > 30min)
                End(session, "Dungeon Clear stopped after 30 minutes paused.");
            return;
        }
        // Someone outside the instance (a released ghost, a teleport) pauses after a short grace.
        Map* map = InstanceOf(session);
        bool present = map != nullptr;
        for (Member const& member : session.members)
        {
            Player* player = ObjectAccessor::FindConnectedPlayer(member.guid);
            if (!player || !player->IsInWorld() || player->GetMap() != map || player->IsBeingTeleportedFar())
            {
                present = false;
                reason = member.name + " is not in the dungeon.";
                if (player && !session.absent)
                    TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: %s absent: in world %d, map %u instance %u, far teleport %d, alive %d, at (%.1f, %.1f, %.1f)",
                        session.leader.ToString().c_str(), member.name.c_str(), player->IsInWorld(), player->GetMapId(), player->GetInstanceId(),
                        player->IsBeingTeleportedFar(), player->IsAlive(), player->GetPositionX(), player->GetPositionY(), player->GetPositionZ());
            }
        }
        if (!present)
        {
            if (!session.absent)
            {
                session.absent = true;
                session.absentSince = now;
            }
            else if (now - session.absentSince > 10s)
            {
                session.absent = false;
                Pause(session, reason.empty() ? "You are not in the dungeon." : reason);
            }
            return;
        }
        session.absent = false;
        if (TakenOver(session, reason))
        {
            Pause(session, reason);
            return;
        }
        Member* tankMember = session.Tank();
        Player* tank = Bot(tankMember);
        if (!tank)
            return;

        bool const combat = InCombat(session);
        if (combat)
            session.lastCombat = now;
        if (combat && session.state != State::Pull && session.state != State::Fight)
        {
            HaltAll(session);
            ++session.unplanned;
            session.plannedFight = false;
            TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: unplanned fight while %s: %s", session.leader.ToString().c_str(),
                Name(session.state), Attackers(session).c_str());
            Enter(session, State::Fight);
            return;
        }

        if (session.state != State::Fight && session.state != State::Recover && Judge(Party(session)) != AfterFight::Continue)
        {
            HaltAll(session);
            Enter(session, State::Recover);  // someone died outside a fight
            return;
        }

        switch (session.state)
        {
            case State::Rest: DoRest(session, *tank, now); break;
            case State::Plan: DoPlan(session, *tank, *map, now); break;
            case State::Approach: DoApproach(session, *tank, *tankMember, now); break;
            case State::Pull: DoPull(session, *tank, now); break;
            case State::Fight: DoFight(session, *tank, combat, now); break;
            case State::Recover: DoRecover(session, now); break;
            case State::Travel: DoTravel(session, *tank, *tankMember); break;
            case State::BossSetup: DoBossSetup(session, *tank, *tankMember); break;
            case State::BossWait: DoBossWait(session, *tank, *map, now); break;
            case State::Paused: break;
        }
    }

    void DoRest(Session& session, Player& tank, Clock::time_point now)
    {
        // After a fight the tank goes back to the last spot the planner cleared and the party
        // regroups there: where a fight ends can be inside another pack's or a boss's reach.
        Point const camp = session.safe ? *session.safe : At(tank);
        Member* tankMember = session.Tank();
        bool scattered = Distance(At(tank), camp) > 4.0f;
        for (Member const& member : session.members)
            if (Player* player = member.bot && !member.tank ? Bot(&member) : nullptr)
                scattered |= player->IsAlive() && (member.destination || Distance(At(*player), camp) > 15.0f);
        if (scattered && tankMember)
        {
            bool failed = false;
            bool const party = Gather(session, camp, failed);
            Move const move = MoveTo(tank, *tankMember, camp, 3.0f);
            if ((!party || move != Move::Arrived) && !failed && move != Move::Failed)
            {
                session.waiting = "regrouping";
                return;
            }
            for (Member& member : session.members)
                member.destination.reset();
        }
        std::string who;
        if (!HumansNear(session, At(tank), who))
        {
            session.waiting = "waiting for " + who + " to catch up";
            if (now >= session.nextNotice)
            {
                session.nextNotice = now + 30s;
                Tell(session, "waiting for " + who + " to come within 40 yards of " + tank.GetName() + ".");
            }
            return;
        }
        auto const waited = std::chrono::duration_cast<std::chrono::seconds>(now - session.since);
        switch (Rested(Party(session), waited))
        {
            case Rest::Ready:
                Enter(session, State::Plan);
                break;
            case Rest::Waiting:
                session.waiting = "waiting for health and mana";
                break;
            case Rest::Stalled:
                Pause(session, "The party is not recovering health or mana.");
                break;
        }
    }

    void DoPlan(Session& session, Player& tank, Map& map, Clock::time_point now)
    {
        Segment const& segment = session.Current();
        if (segment.kind == SegmentKind::Boss)
        {
            Creature* boss = FindBoss(map, segment.boss);
            if (!boss || !boss->IsAlive())
            {
                InstanceScript* instance = map.ToInstanceMap() ? map.ToInstanceMap()->GetInstanceScript() : nullptr;
                if (segment.encounterData && instance && instance->GetData(segment.encounterData) != DONE)
                {
                    Pause(session, std::string(segment.name) + " is gone but the encounter is not recorded as done.");
                    return;
                }
                Tell(session, std::string(segment.name) + " is defeated.");
                NextSegment(session);
                return;
            }
            Enter(session, Distance(At(tank), segment.tankSpot) <= 3.0f ? State::BossWait : State::BossSetup);
            return;
        }
        if (now < session.nextPlan)
            return;
        session.nextPlan = now + 2s;

        Rules const rules = RulesFor(segment);
        std::map<uint64, Creature*> handles;
        std::vector<Mob> const mobs = Collect(session, tank, handles);
        std::vector<Point> const& route = session.paths[session.segment];
        if (Targets(mobs, route, rules).empty())
        {
            session.noPlanSince.reset();
            Enter(session, State::Travel);
            return;
        }
        std::vector<uint64_t> unplannable;
        auto const candidates = [&](Mob const& mob) { return Spots(session, tank, mob, rules); };
        auto const lineOfSight = [&](Point const& spot, Mob const& mob)
        {
            return map.isInLineOfSight(spot.x, spot.y, spot.z + 2.0f, mob.pos.x, mob.pos.y, mob.pos.z + 2.0f,
                tank.GetPhaseMask(), VMAP::ModelIgnoreFlags::Nothing);
        };
        std::optional<Plan> plan = Choose(mobs, route, rules, candidates, lineOfSight, session.rejected, &unplannable);
        if (plan)
        {
            session.noPlanSince.reset();
            session.plan = plan;
            Creature* target = handles[plan->target];
            session.pullTarget = target->GetGUID();
            session.pullKey = plan->pull.key;
            TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: plan %s (%u) pack %u from (%.1f, %.1f, %.1f) range %.1f walk %.1f",
                session.leader.ToString().c_str(), target->GetName().c_str(), target->GetSpawnId(), uint32(plan->pack.size()),
                plan->pull.spot.x, plan->pull.spot.y, plan->pull.spot.z, Distance2d(plan->pull.spot, At(*target)),
                Length(plan->pull.walk));
            Enter(session, State::Approach);
            return;
        }
        for (uint64 id : unplannable)
            ++session.noSpotRounds[id];
        if (!session.noPlanSince)
            session.noPlanSince = now;
        session.waiting = "no clean pull spot yet";
        if (now - *session.noPlanSince < 30s)
            return;
        // Units that never offered a usable spot (no line of sight, never reachable) are left alone.
        std::vector<std::string> names;
        for (uint64 id : unplannable)
            if (session.noSpotRounds[id] >= 10 && handles.count(id))
            {
                session.skipped.insert(id);
                names.push_back(handles[id]->GetName());
            }
        session.noPlanSince.reset();
        if (names.empty())
        {
            Pause(session, "No safe pull spot was found.");
            return;
        }
        std::string list;
        for (std::string const& name : names)
            list += (list.empty() ? "" : ", ") + name;
        session.skippedNames.insert(session.skippedNames.end(), names.begin(), names.end());
        Tell(session, "leaving alone (no clean pull from the route): " + list + ".");
    }

    void DoApproach(Session& session, Player& tank, Member& tankMember, Clock::time_point now)
    {
        Creature* target = ObjectAccessor::GetCreature(tank, session.pullTarget);
        if (!session.plan || !target || !target->IsAlive() || target->IsInCombat())
        {
            HaltAll(session);
            Enter(session, State::Plan);
            return;
        }
        Plan const& plan = *session.plan;
        bool failed = false;
        bool const partyThere = Gather(session, plan.party, failed);
        Move const move = MoveTo(tank, tankMember, plan.pull.spot, 1.5f, &plan.pull.walk);
        if (move == Move::Failed || failed || now - session.since > 60s)
        {
            HaltAll(session);
            session.rejected.insert({plan.target, plan.pull.key});
            if (++session.approachFailures >= 3)
            {
                Pause(session, tank.GetName() + " could not reach three pull spots in a row (stuck?).");
                return;
            }
            Tell(session, "could not reach the pull spot for " + target->GetName() + "; trying another.");
            Enter(session, State::Plan);
            return;
        }
        std::string who;
        if (move == Move::Arrived)
            session.safe = plan.pull.spot;
        if (move != Move::Arrived || !partyThere)
        {
            session.waiting = move != Move::Arrived ? "tank moving" : "party moving";
            return;
        }
        if (!HumansNear(session, plan.party, who))
        {
            session.waiting = "waiting for " + who;
            if (now >= session.nextNotice)
            {
                session.nextNotice = now + 30s;
                Tell(session, "waiting for " + who + " to join the party behind " + tank.GetName() + ".");
            }
            return;
        }
        Enter(session, State::Pull);
    }

    void DoPull(Session& session, Player& tank, Clock::time_point now)
    {
        Creature* target = ObjectAccessor::GetCreature(tank, session.pullTarget);
        if (!target || !target->IsAlive())
        {
            Enter(session, State::Plan);
            return;
        }
        if (target->IsInCombat())
        {
            ++session.pulls;
            session.approachFailures = 0;
            session.plannedFight = true;
            Tell(session, tank.GetName() + " pulled " + target->GetName() + ".");
            Enter(session, State::Fight);
            return;
        }
        // A patrolling unit the route must not pull (a boss) may pass close to the pack:
        // hold the pull until it walks away again, for up to 45 seconds.
        if (!session.firstCast && now - session.since < 45s)
            for (uint32 entry : session.Current().avoid)
                for (auto const& spawn : tank.GetMap()->GetCreatureBySpawnIdStore())
                    if (Creature* guard = spawn.second; guard && guard->GetEntry() == entry && guard->IsAlive() &&
                        guard->GetGUID() != target->GetGUID() && guard->GetDistance2d(target) < 28.0f)
                    {
                        session.waiting = "waiting for " + guard->GetName() + " to walk away";
                        return;
                    }
        if (!session.firstCast)
            session.firstCast = now;
        if (now - *session.firstCast > 8s)
        {
            session.rejected.insert({target->GetGUID().GetRawValue(), session.pullKey});
            if (++session.approachFailures >= 3)
            {
                Pause(session, tank.GetName() + " failed three pulls in a row (stuck?).");
                return;
            }
            Tell(session, "the pull on " + target->GetName() + " did not land; trying another spot.");
            Enter(session, State::Plan);
            return;
        }
        if (now < session.nextCast)
            return;
        session.nextCast = now + 1500ms;
        PlayerbotAI* ai = GET_PLAYERBOT_AI(&tank);
        if (!ai || tank.IsNonMeleeSpellCasted(false))
            return;
        for (uint32 spell : PullSpells(tank.GetClass()))
            if (tank.HasSpell(spell) && tank.GetSpellHistory()->IsReady(spell) && ai->CastSpell(spell, target))
            {
                TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: %s cast %u on %s at %.1f yards",
                    session.leader.ToString().c_str(), tank.GetName().c_str(), spell, target->GetName().c_str(), tank.GetDistance(target));
                break;
            }
    }

    void DoFight(Session& session, Player& tank, bool combat, Clock::time_point now)
    {
        if (combat || now - session.lastCombat < 2s)
        {
            session.waiting = session.plannedFight ? "planned pull" : "unplanned fight";
            Support(session, tank, now);
            if (now >= session.nextNotice)
            {
                session.nextNotice = now + 3s;
                TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: fight %s", session.leader.ToString().c_str(), Snapshot(session, tank).c_str());
            }
            return;
        }
        for (Member& member : session.members)
            if (!member.tank)
                member.destination.reset();
        Enter(session, State::Recover);
    }

    // Healer and ranged bots that are out of reach or sight of the tank close to 15 yards of it.
    void Support(Session& session, Player& tank, Clock::time_point now)
    {
        if (!tank.IsAlive())
            return;
        for (Member& member : session.members)
        {
            Player* player = member.bot && !member.tank ? Bot(&member) : nullptr;
            if (!player || !player->IsAlive() || player->HasUnitState(UNIT_STATE_ROOT | UNIT_STATE_STUNNED | UNIT_STATE_CASTING))
                continue;
            float const distance = player->GetDistance(&tank);
            bool const sight = player->IsWithinLOSInMap(&tank);
            bool const reach = (distance <= (member.healer ? 30.0f : 32.0f) && sight) || distance <= 8.0f;
            float const want = sight ? 15.0f : 4.0f;  // without line of sight, come right up to the tank
            if (member.spline && *member.spline == player->movespline->GetId() && !player->movespline->Finalized())
                continue;  // our catch-up move is still running
            member.spline.reset();
            if (reach || now < member.nextSupport)
                continue;
            member.nextSupport = now + 3s;
            std::optional<std::vector<Point>> path = Walk(*player, At(*player), At(tank), 120.0f);
            if (!path)
                continue;
            float const length = Length(*path);
            if (length <= want + 1.0f)
                continue;
            std::vector<Point> partial;
            float walked = 0.0f;
            partial.push_back(path->front());
            for (size_t i = 1; i < path->size(); ++i)
            {
                float const leg = Distance((*path)[i - 1], (*path)[i]);
                if (walked + leg >= length - want)
                {
                    partial.push_back(Along({(*path)[i - 1], (*path)[i]}, length - want - walked));
                    break;
                }
                walked += leg;
                partial.push_back((*path)[i]);
            }
            Movement::PointsArray points;
            points.push_back(G3D::Vector3(player->GetPositionX(), player->GetPositionY(), player->GetPositionZ()));
            for (size_t i = 1; i < partial.size(); ++i)
                points.push_back(G3D::Vector3(partial[i].x, partial[i].y, partial[i].z));
            if (points.size() < 2)
                continue;
            Movement::MoveSplineInit init(player);
            init.MovebyPath(points);
            init.SetWalk(false);
            init.Launch();
            member.spline = player->movespline->GetId();
            TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %s closes in on %s (%.1f yards%s)", session.leader.ToString().c_str(),
                member.name.c_str(), tank.GetName().c_str(), distance, sight ? "" : ", no line of sight");
        }
    }

    std::string Snapshot(Session& session, Player& tank)
    {
        std::ostringstream out;
        for (Member const& member : session.members)
            if (Player* player = ObjectAccessor::FindPlayer(member.guid))
            {
                PlayerbotAI* ai = member.bot ? GET_PLAYERBOT_AI(player) : nullptr;
                Unit* victim = player->GetVictim();
                out << member.name << "[" << (player->IsInCombat() ? "C" : "-")
                    << (ai ? (ai->GetState() == BOT_STATE_COMBAT ? "c" : ai->GetState() == BOT_STATE_DEAD ? "d" : "n") : "h")
                    << " hp" << int(player->GetHealthPct()) << " mp" << (player->GetPowerType() == POWER_MANA ? int(player->GetPowerPct(POWER_MANA)) : -1)
                    << " d" << int(player->GetDistance(&tank)) << (player->IsWithinLOSInMap(&tank) ? "" : " noLoS")
                    << (victim ? " ->" + victim->GetName() : "") << "] ";
            }
        return out.str();
    }

    void DoRecover(Session& session, Clock::time_point now)
    {
        std::vector<Vitals> const party = Party(session);
        switch (Judge(party))
        {
            case AfterFight::Continue:
                if (session.waiting.find("resurrected") != std::string::npos)
                    Tell(session, "everyone is back on their feet.");
                Enter(session, State::Rest);
                return;
            case AfterFight::Wipe:
                Pause(session, "The party wiped. Release and run back (whisper 'summon' to bring bots), resurrect everyone, then resume.");
                return;
            case AfterFight::AwaitResurrection:
                break;
        }
        std::string dead;
        for (size_t i = 0; i < party.size(); ++i)
            if (!party[i].alive)
                dead += (dead.empty() ? "" : ", ") + session.members[i].name;
        if (session.waiting.empty())
            Tell(session, "waiting up to a minute for " + dead + " to be resurrected.");
        session.waiting = "waiting for " + dead + " to be resurrected";
        if (now - session.since > 60s)
            Pause(session, dead + " died. Resurrect them, then resume.");
    }

    // The route's packs are cleared: walk on to the end of the section in short legs.
    void DoTravel(Session& session, Player& tank, Member& tankMember)
    {
        std::vector<Point> const& route = session.paths[session.segment];
        if (route.empty())
        {
            NextSegment(session);
            return;
        }
        size_t const at = Nearest(route, At(tank));
        if (at + 2 >= route.size() || Distance(At(tank), route.back()) <= 3.0f)
        {
            HaltAll(session);
            NextSegment(session);
            return;
        }
        if (!session.travelLeg)
            session.travelLeg = std::min(route.size() - 1, at + 40);
        size_t const leg = *session.travelLeg;
        Point const goal = route[leg];
        bool failed = false;
        Gather(session, route[leg >= 8 ? leg - 8 : 0], failed);
        Move const move = MoveTo(tank, tankMember, goal, 2.5f);
        if (move == Move::Failed || failed)
        {
            Pause(session, "The party could not walk on along " + std::string(session.Current().name) + " (stuck?).");
            return;
        }
        if (move == Move::Arrived)
        {
            // Re-check for packs that walked into the route before the next leg.
            session.safe = goal;
            Enter(session, State::Plan);
        }
    }

    Creature* FindBoss(Map& map, uint32 entry)
    {
        for (auto const& spawn : map.GetCreatureBySpawnIdStore())
            if (spawn.second && spawn.second->GetEntry() == entry && spawn.second->IsInWorld())
                return spawn.second;
        return nullptr;
    }

    void DoBossSetup(Session& session, Player& tank, Member& tankMember)
    {
        Segment const& segment = session.Current();
        bool failed = false;
        bool const partyThere = Gather(session, segment.partySpot, failed);
        Move const move = MoveTo(tank, tankMember, segment.tankSpot, 1.5f);
        if (move == Move::Failed || failed)
        {
            Pause(session, std::string("The party could not take positions for ") + segment.name + " (stuck?).");
            return;
        }
        if (move == Move::Arrived)
            session.safe = segment.tankSpot;
        if (move == Move::Arrived && partyThere)
            Enter(session, State::Rest);  // rest in position, then Plan sends us to BossWait
    }

    void DoBossWait(Session& session, Player& tank, Map& map, Clock::time_point now)
    {
        Segment const& segment = session.Current();
        Creature* boss = FindBoss(map, segment.boss);
        if (!boss || !boss->IsAlive())
        {
            Enter(session, State::Plan);
            return;
        }
        std::string who;
        if (!HumansNear(session, segment.partySpot, who))
        {
            session.waiting = "waiting for " + who;
            return;
        }
        session.waiting = "boss at " + std::to_string(int(tank.GetDistance2d(boss))) + " yards";
        if (tank.GetDistance2d(boss) <= segment.pullRange && tank.IsWithinLOSInMap(boss))
        {
            session.pullTarget = boss->GetGUID();
            session.pullKey = 0;
            Tell(session, tank.GetName() + " is pulling " + segment.name + ".");
            Enter(session, State::Pull);
            return;
        }
        if (now - session.since > 120s)
            Pause(session, std::string(segment.name) + " never came within reach of the pull spot.");
    }

    bool Enabled = false;
    Clock::time_point NextTick;
    std::map<ObjectGuid, Session> Sessions;
};
}

#endif
