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
#include "DatabaseEnv.h"
#include "DBCStores.h"
#include "Group.h"
#include "InstanceScript.h"
#include "Item.h"
#include "Log.h"
#include "Map.h"
#include "MoveSpline.h"
#include "ModuleContent.h"
#include "MoveSplineInit.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "PathGenerator.h"
#include "Player.h"
#include "PlayerbotAIConfig.h"
#include "PlayerbotSpec.h"
#include "Playerbots.h"
#include "Spell.h"
#include "SpellHistory.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "WorldSession.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <limits>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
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

static_assert(CLASS_WARRIOR == 1 && CLASS_PALADIN == 2 && CLASS_DEATH_KNIGHT == 6 && CLASS_MONK == 10 && CLASS_DRUID == 11,
    "Planner.h Openers() uses these class ids");

// The ranged openers this tank knows at its level, best first; empty means a body pull.
inline std::vector<Opener> KnownOpeners(Player& tank)
{
    std::vector<Opener> known;
    for (Opener const& opener : Openers(tank.GetClass()))
        if (tank.HasSpell(opener.spell))
            known.push_back(opener);
    return known;
}

inline std::string PullDescription(Player& tank)
{
    std::vector<Opener> const known = KnownOpeners(tank);
    return known.empty() ? tank.GetName() + " has no ranged pull at level " + std::to_string(tank.GetLevel()) +
        " and walks in to pull" : tank.GetName() + " pulls with " + known.front().name;
}

// A walkable ground path on the navmesh, or nothing (with the reason in `why`, if given).
inline std::optional<std::vector<Point>> Walk(Unit& unit, Point const& from, Point const& to, float maxLength,
    std::string* why = nullptr, float slack = 2.0f)
{
    PathGenerator path(&unit);
    path.UseBotFilter();  // the same path for a GM's survey probe as for the bots
    path.CalculatePath(from.x, from.y, from.z, to.x, to.y, to.z);
    if (path.GetPathType() == PathType(PATHFIND_SHORTCUT | PATHFIND_NOPATH))
    {
        // Path smoothing gives up now and then on a corner of the mesh (BuildPointPath) although the polygon
        // corridor is fine (Blackfathom Deeps, a bot on the first pool's shore): walk the corridor's corners instead.
        path.SetUseStraightPath(true);
        path.CalculatePath(from.x, from.y, from.z, to.x, to.y, to.z);
    }
    std::string problem;
    if (path.GetPathType() != PATHFIND_NORMAL || path.GetPath().size() < 2)
        problem = "no navmesh path (type " + std::to_string(uint32(path.GetPathType())) + ")";
    else if (!path.HasGroundOnlyCorridor())
        problem = "the path takes an off-mesh link (a jump or a drop)";
    else if ((path.GetActualEndPosition() - path.GetEndPosition()).squaredLength() > slack * slack)
    {
        G3D::Vector3 const end = path.GetActualEndPosition();
        std::ostringstream out;
        out.setf(std::ios::fixed);
        out.precision(1);
        out << "the path stops short, at (" << end.x << ", " << end.y << ", " << end.z << ")";
        problem = out.str();
    }
    else if (path.getPathLength() > maxLength)
        problem = "the path is " + std::to_string(int(path.getPathLength())) + " yards, over " + std::to_string(int(maxLength));
    if (!problem.empty())
    {
        if (why)
            *why = problem;
        return std::nullopt;
    }
    std::vector<Point> points;
    for (auto const& p : path.GetPath())
        points.push_back({p.x, p.y, p.z});
    return points;
}

// Where each game object a route uses (an interact segment's object, a door to wait for) is spawned on a map.
using ObjectSpawnMap = std::map<std::pair<uint32, uint32>, std::vector<Point>>;

// Navmesh tiles load with their grids, so a route's legs can only be walked once the grids under its anchors are
// loaded; nobody may have been near the entrance yet when a run starts deeper in. The grids of the objects it uses
// load too, so a far door can be watched.
inline void LoadRouteGrids(Map& map, Route const& route, ObjectSpawnMap const& objects)
{
    auto const load = [&map](Point const& p)
    {
        if (!map.IsGridLoaded(p.x, p.y))
            map.LoadGrid(p.x, p.y);
    };
    for (Segment const& segment : route.segments)
    {
        for (Point const& anchor : segment.anchors)
            load(anchor);
        if (HasSpots(segment))
        {
            load(segment.tankSpot);
            load(segment.partySpot);
        }
        for (uint32 entry : {segment.object, segment.door})
            if (auto it = objects.find({route.map, entry}); entry && it != objects.end())
                for (Point const& at : it->second)
                    load(at);
    }
}

inline std::string Text(Point const& p)
{
    std::ostringstream out;
    out.setf(std::ios::fixed);
    out.precision(1);
    out << "(" << p.x << ", " << p.y << ", " << p.z << ")";
    return out.str();
}

class Runtime
{
public:
    enum class State { Rest, Plan, Approach, Pull, Fight, Recover, Travel, BossSetup, BossWait, Use, Hold, Drop, Paused };

    static constexpr char const* SuspendedStrategies[] = {"follow", "stay", "loot", "gather", "quest", "rpg", "new rpg",
        "travel", "grind", "explore", "move random"};

    void Configure(bool enabled)
    {
        Enabled = enabled && sConfigMgr->GetBoolDefault("LegendsBots.DungeonClear", false);
        CrowdControlEnabled = sConfigMgr->GetBoolDefault("LegendsBots.DungeonClear.CrowdControl", true);
        // Only the routes listed hold the tank's ground (see GuardTank): other routes run as before.
        HoldRoutes = ParseRouteFilter(sConfigMgr->GetStringDefault("LegendsBots.DungeonClear.HoldPullSpot", "34:1"));
        for (std::string const& problem : HoldRoutes.problems)
            TC_LOG_ERROR("server.loading", "mod_legends_bots: LegendsBots.DungeonClear.HoldPullSpot: %s", problem.c_str());
        if (!Enabled)
            while (!Sessions.empty())
                End(Sessions.begin()->second, "Dungeon Clear was disabled.");
        TC_LOG_INFO("server.loading", "mod_legends_bots: Dungeon Clear %s", Enabled ? "enabled" : "disabled");
        LoadRoutes();
    }

    // Reads and checks the route tables; running sessions keep the route they started with.
    void LoadRoutes()
    {
        Loaded.clear();
        Filter = ParseRouteFilter(sConfigMgr->GetStringDefault("LegendsBots.DungeonClear.Routes", "574:1"));
        for (std::string const& problem : Filter.problems)
            TC_LOG_ERROR("server.loading", "mod_legends_bots: LegendsBots.DungeonClear.Routes: %s", problem.c_str());
        if (!Enabled)
            return;
        bool installed = false;
        for (ModuleContentStatus const& status : ModuleContent::GetStatus())
            if (status.Feature->Module == "mod_legends_bots" && status.Feature->Name == "DungeonRoutes")
                installed = status.Enabled && status.Applied;
        if (!installed)
        {
            TC_LOG_ERROR("server.loading", "mod_legends_bots: Dungeon Clear has no routes: the route tables are not installed "
                "(LegendsBots.DungeonRoutes = 1 and a restart install them).");
            return;
        }

        std::vector<RouteRow> routes;
        std::vector<SegmentRow> segments;
        std::vector<PointRow> points;
        std::vector<UnitRow> units;
        if (QueryResult result = WorldDatabase.Query("SELECT `id`, `map`, `difficulty`, `name`, `min_level`, `enabled`, `wing`, `partial` "
                "FROM `legends_dungeon_route`"))
            do
            {
                Field* f = result->Fetch();
                routes.push_back({f[0].GetUInt32(), f[1].GetUInt32(), f[2].GetUInt32(), f[3].GetString(), f[4].GetUInt32(),
                    f[5].GetUInt32() != 0, f[6].GetString(), f[7].GetUInt32() != 0});
            } while (result->NextRow());
        if (QueryResult result = WorldDatabase.Query("SELECT `route`, `segment`, `name`, `kind`, `corridor`, `boss`, `tank_x`, `tank_y`, "
            "`tank_z`, `party_x`, `party_y`, `party_z`, `pull_range`, `encounter_data`, `min_pull`, `object`, `door`, `wait_value`, "
            "`timeout`, `clear`, `hold` FROM `legends_dungeon_segment`"))
            do
            {
                Field* f = result->Fetch();
                segments.push_back({f[0].GetUInt32(), f[1].GetUInt32(), f[2].GetString(), f[3].GetString(), f[4].GetFloat(),
                    f[5].GetUInt32(), {f[6].GetFloat(), f[7].GetFloat(), f[8].GetFloat()},
                    {f[9].GetFloat(), f[10].GetFloat(), f[11].GetFloat()}, f[12].GetFloat(), f[13].GetUInt32(), f[14].GetFloat(),
                    f[15].GetUInt32(), f[16].GetUInt32(), f[17].GetUInt32(), f[18].GetUInt32(), f[19].GetUInt32() != 0, f[20].GetUInt32() != 0});
            } while (result->NextRow());
        if (QueryResult result = WorldDatabase.Query("SELECT `route`, `segment`, `point`, `x`, `y`, `z` FROM `legends_dungeon_point`"))
            do
            {
                Field* f = result->Fetch();
                points.push_back({f[0].GetUInt32(), f[1].GetUInt32(), f[2].GetUInt32(), {f[3].GetFloat(), f[4].GetFloat(), f[5].GetFloat()}});
            } while (result->NextRow());
        if (QueryResult result = WorldDatabase.Query("SELECT `route`, `segment`, `entry`, `role` FROM `legends_dungeon_unit`"))
            do
            {
                Field* f = result->Fetch();
                units.push_back({f[0].GetUInt32(), f[1].GetUInt32(), f[2].GetUInt32(), f[3].GetString()});
            } while (result->NextRow());

        Assembly assembly = Assemble(routes, segments, points, units);
        ObjectSpawns.clear();
        for (std::string const& problem : assembly.problems)
            TC_LOG_ERROR("server.loading", "mod_legends_bots: Dungeon Clear refused %s", problem.c_str());
        for (Route& route : assembly.routes)
        {
            std::vector<std::string> problems = GameChecks(route);
            for (std::string const& problem : problems)
                TC_LOG_ERROR("server.loading", "mod_legends_bots: Dungeon Clear refused %s: %s", Describe(route.id, route.name).c_str(), problem.c_str());
            if (!problems.empty())
                continue;
            for (Segment const& segment : route.segments)
                for (uint32 entry : {segment.object, segment.door})
                    if (entry)
                        ObjectSpawns[{route.map, entry}];
            Loaded.push_back(std::make_shared<Route const>(std::move(route)));
        }
        if (!ObjectSpawns.empty())
            for (auto const& [spawn, data] : sObjectMgr->GetAllGOData())
                if (auto it = ObjectSpawns.find({data.mapid, data.id}); it != ObjectSpawns.end())
                    it->second.push_back({data.posX, data.posY, data.posZ});
        std::string allowed;
        for (auto const& route : Loaded)
            if (Filter.Allows(route->map, route->difficulty))
                allowed += (allowed.empty() ? "" : "; ") + route->name;
        TC_LOG_INFO("server.loading", "mod_legends_bots: Dungeon Clear routes: %u loaded, %u switched off, %u refused; running: %s",
            uint32(Loaded.size()), uint32(assembly.disabled.size()), uint32(routes.size() - Loaded.size() - assembly.disabled.size()),
            allowed.empty() ? "none" : allowed.c_str());
    }

    bool Command(ChatHandler& chat, std::string_view args)
    {
        Player* leader = chat.GetSession()->GetPlayer();
        if (!Enabled || !sPlayerbotAIConfig->enabled || !leader || leader->GetSession()->IsBot() || GET_PLAYERBOT_AI(leader))
            return Reply(chat, "Legends Dungeon Clear is unavailable.");
        std::vector<std::string> words;
        {
            std::istringstream in{std::string(args)};
            for (std::string word; in >> word; )
                words.push_back(word);
        }
        std::string const verb = words.empty() ? std::string() : words.front();
        auto it = Sessions.find(leader->GetGUID());
        if (verb == "check" || verb == "path")
        {
            if (chat.GetSession()->GetSecurity() < SEC_GAMEMASTER)
                return Reply(chat, "Route survey commands are for game masters.");
            if (verb == "check")
                return words.size() == 1 ? CheckHere(chat, *leader) : Reply(chat, "Usage: .legends dungeon check");
            Point to;
            try
            {
                if (words.size() != 4)
                    throw std::invalid_argument("count");
                to = {std::stof(words[1]), std::stof(words[2]), std::stof(words[3])};
            }
            catch (std::exception const&)
            {
                return Reply(chat, "Usage: .legends dungeon path <x> <y> <z>");
            }
            return PathHere(chat, *leader, to);
        }
        if (verb == "start" && words.size() > 1)
        {
            if (it != Sessions.end())
                return Reply(chat, "Dungeon Clear is already running. Use status, pause, resume or stop.");
            if (words[1] != "respec" || words.size() < 3 || words.size() > 4 || (words.size() == 4 && words[3] != "confirm"))
                return Reply(chat, "Usage: .legends dungeon start, or .legends dungeon start respec <bot> [confirm]");
            return Respec(chat, *leader, words[2], words.size() == 4);
        }
        if (verb == "start")
            return it != Sessions.end() ? Reply(chat, "Dungeon Clear is already running. Use status, pause, resume or stop.") :
                Start(chat, *leader);
        if (verb == "status")
        {
            if (it != Sessions.end())
                return Reply(chat, Status(it->second));
            auto last = LastRun.find(leader->GetGUID());
            return Reply(chat, last == LastRun.end() ? std::string("Dungeon Clear is not running.") :
                "Dungeon Clear is not running. Last run: " + last->second);
        }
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
        if (verb == "routes")
            return Reply(chat, "Dungeon Clear routes: " + Supported() + ".");
        return Reply(chat, "Usage: .legends dungeon start|status|pause|resume|stop|routes, or start respec <bot> [confirm]" +
            std::string(chat.GetSession()->GetSecurity() >= SEC_GAMEMASTER ? "; GM: check, path <x> <y> <z>" : ""));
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
    struct Caster
    {
        ObjectGuid guid;
        CrowdControlSpell spell;
    };

    struct Mark
    {
        uint8 icon = 0;
        ObjectGuid target;
        ObjectGuid caster;
        std::string name;
    };

    // Raid icons for crowd control, one per caster; skull and cross stay free for kill orders.
    static constexpr std::pair<uint8, char const*> HoldIcons[] = {{4, "moon"}, {5, "square"}, {3, "triangle"}, {2, "diamond"},
        {1, "circle"}};

    // Units with no clean pull farther than DeferRange from the tank are tried again from closer; the walk on stops
    // DeferStop yards short of them (see DoPlan, DoTravel).
    static constexpr float DeferRange = 50.0f;
    static constexpr float DeferStop = 35.0f;
    // The last unit of a clear section is pulled from this far from the boss it wakes (see DoPlan): beyond the Foe
    // Reaper 5000's reach for a level 18 tank (attack distance 18 plus both bodies, 24 yards) and the few yards a fight
    // moves.
    static constexpr float WakeDistance = 28.0f;

    struct Member
    {
        ObjectGuid guid;
        std::string name;
        bool bot = false;
        bool tank = false;
        bool healer = false;
        std::vector<std::string> suspended;  // non-combat strategies switched off for the run, restored on release
        bool controlled = false;
        std::optional<uint32> spline;
        std::optional<Point> destination;
        uint8 failures = 0;
        bool dropped = false;                // drop: stepped off the ledge in this section
        std::optional<Clock::time_point> blinkedAt;  // last move to a destination it had no path to (see MoveTo)
        std::optional<Point> formationBase;  // cached navmesh-checked formation offset
        Point formation;
        Clock::time_point nextSupport;
        std::optional<Clock::time_point> outOfFightSince;  // out of combat while the tank fights (see OutOfFight)
        Clock::time_point nextOutOfFightNote;
        std::optional<std::string> rtiCc;    // the bot's own "rti cc" icon, while Dungeon Clear assigns one (restored on release)
        Clock::time_point nextHold;          // next crowd-control order (see HoldOrders)
        float bestDistance = 0.0f;           // movement progress toward `destination`
        Clock::time_point progressAt;
        bool pullStay = false;               // Dungeon Clear gave the tank the combat "stay" strategy (see GuardTank)
        bool combatStay = false;             // the tank had a player's combat stay order before the run (see Control)
    };

    // Whether the party wears a unit down: it lost health between two looks three or more seconds apart (a new unit
    // is only looked at). The tank's waits before walking past idle units to a unit do not count while it does (see
    // GuardTank and Rescue): it is coming down anyway.
    struct WearWatch
    {
        ObjectGuid unit;
        float health = 0.0f;
        Clock::time_point at;
        bool dropping = false;

        bool Dropping(Unit const& target, Clock::time_point now)
        {
            if (unit != target.GetGUID())
            {
                unit = target.GetGUID();
                health = target.GetHealthPct();
                at = now;
                dropping = false;
            }
            else if (now - at >= std::chrono::seconds(3))
            {
                dropping = target.GetHealthPct() < health - 1.0f;
                health = target.GetHealthPct();
                at = now;
            }
            return dropping;
        }
    };

    struct Session
    {
        ObjectGuid leader;
        ObjectGuid group;
        uint32 mapId = 0;
        uint32 instanceId = 0;
        std::shared_ptr<Route const> route;  // kept across route reloads
        size_t segment = 0;
        std::vector<std::vector<Point>> paths;
        std::vector<Member> members;
        State state = State::Rest;
        Clock::time_point since;
        Clock::time_point lastCombat;
        Clock::time_point nextPlan;
        Clock::time_point nextNotice;
        Clock::time_point nextSnapshot;  // fight snapshots in the debug log, apart from the notices to the leader
        Clock::time_point nextCast;
        Clock::time_point absentSince;
        bool absent = false;
        std::optional<Clock::time_point> noPlanSince;
        std::optional<size_t> travelLeg;
        std::optional<Point> safe;  // last spot the planner cleared for the tank; the party regroups here
        std::optional<Plan> plan;
        ObjectGuid pullTarget;
        uint32 pullKey = 0;
        bool bodyPull = false;  // the tank knows no ranged opener (checked before each plan)
        uint8 approachFailures = 0;  // pull spots in a row the tank could not reach or pull from
        std::optional<Clock::time_point> firstCast;
        std::optional<Clock::time_point> outOfReachSince;  // a patrolling target walked out of opener range
        bool plannedFight = false;
        uint32 pulls = 0;
        uint32 unplanned = 0;
        Rejected rejected;
        std::set<uint64> skipped;
        std::vector<std::string> skippedNames;
        std::map<uint64, Point> deferred;  // units far ahead with no clean pull yet, tried again from closer (see DoPlan)
        std::optional<bool> wakesNext;     // this clear section wakes the next section's boss (asleep when it began; see DoPlan)
        std::map<uint64, uint32> noSpotRounds;
        std::map<uint64, uint32> landFailures;  // pulls that went off on this unit but never brought it in
        std::map<uint64, uint8> neighbourReplans;  // pulls planned again because a unit came next to the target
        uint8 uses = 0;              // interact: times the tank used the object in this section
        Clock::time_point nextUse;
        bool objectChanged = false;  // interact: the used object changed state (or went away) after a use
        std::optional<Point> join;   // travel: the point of this section's path to walk back to first
        std::string waiting;
        std::string pauseReason;
        std::optional<Clock::time_point> dropSince;  // drop: when the first bot stepped off
        std::optional<Clock::time_point> idleCombatSince;  // in combat, but nobody fights (see Unstick)
        bool idleLogged = false;
        std::vector<Caster> casters;  // crowd control in the party, in Mob::ccBy bit order (see Casters)
        std::vector<std::pair<ObjectGuid, size_t>> holds;  // the planned pull's crowd control: (unit, caster index)
        bool unplannedHolds = false;  // this unplanned fight's crowd control was chosen (see HoldUnplanned)
        size_t unplannedCount = 0;    // elites and civilians in the unplanned fight when its crowd control was chosen
        std::set<ObjectGuid> joined;  // units seen in this fight (see LogJoiners)
        std::vector<Mark> marks;      // raid icons Dungeon Clear set for crowd control
        ObjectGuid released;          // a held unit taken off its mark to be fought (see Unhold)
        std::string holdBlocker;      // debug: what keeps the fight going while units are held
        std::string tankKeepsOff;     // debug: why the tank holds its ground (see GuardTank)
        std::optional<Clock::time_point> guardSince;  // the tank holds off from a target out of reach since (see GuardTank)
        Clock::duration guardTotal{};  // ... and before that, in this fight
        Clock::time_point nextFightNote;  // debug (see Unstick)
        std::optional<Clock::time_point> hiddenSince;  // units fight the party from out of the tank's sight (see SeekHidden)
        std::optional<Clock::time_point> seekingUntil;  // the tank walks into sight of one of them
        std::optional<Clock::time_point> seekRefusedSince;  // that walk would pass idle units (see SeekHidden)
        std::optional<Clock::time_point> rescueRefusedSince;  // Rescue left a unit hitting the party alone (see Rescue)
        std::set<uint64> nudged;  // units of a clear section no spot sees, walked up to once (see DoPlan)
        WearWatch guardWatch;   // the tank's target while it holds off (see GuardTank)
        WearWatch rescueWatch;  // the unit Rescue leaves to the party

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
            case State::BossSetup: return "taking positions";
            case State::BossWait: return "waiting for the boss to come into reach";
            case State::Use: return "using an object";
            case State::Hold: return "waiting";
            case State::Drop: return "dropping down";
            case State::Paused: return "paused";
        }
        return "unknown";
    }

    static bool NormalParty(Group const* group)
    {
        return group && !group->isRaidGroup() && !group->isBGGroup() && !group->isBFGroup() && !group->isLFGGroup();
    }

    // The chat-order control rule: a bot the leader added (owned), or a managed random bot that
    // joined the leader's party (a .legends recruit or a manual invite) and took the leader as master.
    // Either way the bot's own playerbot security must let the leader give it every command.
    static PlayerbotAI* Controlled(Player& leader, Player* bot)
    {
        PlayerbotAI* ai = bot ? GET_PLAYERBOT_AI(bot) : nullptr;
        if (!ai || !bot->GetSession() || !bot->GetSession()->IsBot() || ai->GetMaster() != &leader)
            return nullptr;
        PlayerbotMgr* owner = GET_PLAYERBOT_MGR(&leader);
        bool const owned = owner && owner->GetPlayerBot(bot->GetGUID()) == bot;
        bool const recruit = sRandomPlayerbotMgr->GetPlayerBot(bot->GetGUID()) == bot && sRandomPlayerbotMgr->IsRandomBot(bot);
        if (!owned && !recruit)
            return nullptr;
        PlayerbotSecurity* security = ai->GetSecurity();
        return security && security->CheckLevelFor(PLAYERBOT_SECURITY_INVITE, true, &leader) &&
            security->CheckLevelFor(PLAYERBOT_SECURITY_ALLOW_ALL, true, &leader) ? ai : nullptr;
    }

    bool Start(ChatHandler& chat, Player& leader)
    {
        if (Sessions.size() >= 4)
            return Reply(chat, "Dungeon Clear is busy; try again later.");
        Group* group = leader.GetGroup();
        if (!NormalParty(group) || !group->IsLeader(leader.GetGUID()))
            return Reply(chat, "Dungeon Clear needs you to lead a normal party (not a raid, battleground or dungeon finder group).");
        Map* map = leader.GetMap();
        std::shared_ptr<Route const> route = map && map->IsDungeon() ? Find(map->GetId(), map->GetDifficulty(), At(leader), true) : nullptr;
        if (!route)
            return Reply(chat, "This dungeon or difficulty is not supported. Supported: " + Supported() + ".");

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
                return Reply(chat, "Everyone must be alive and out of combat to start (" + player->GetName() +
                    (player->IsAlive() ? " is in combat)." : " is dead)."));
            if (player->GetLevel() < route->minLevel)
                return Reply(chat, player->GetName() + " is below level " + std::to_string(route->minLevel) + " for this route.");
            Member member;
            member.guid = player->GetGUID();
            member.name = player->GetName();
            PlayerbotAI* ai = GET_PLAYERBOT_AI(player);
            member.bot = player->GetSession() && player->GetSession()->IsBot() && ai;
            if (member.bot && !Controlled(leader, player))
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
            return Reply(chat, NoTank(session));
        if (!healer)
            return Reply(chat, "Dungeon Clear needs a healer in the party.");

        // Fill in walkable points between route anchors; refuse if the geometry check fails.
        LoadRouteGrids(*map, *route, ObjectSpawns);
        for (Segment const& segment : route->segments)
        {
            std::vector<Point> path;
            for (size_t i = 0; i + 1 < segment.anchors.size(); ++i)
            {
                std::string why;
                auto leg = Walk(*tank, segment.anchors[i], segment.anchors[i + 1], 400.0f, &why);
                if (!leg)
                {
                    TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: route check failed for %s in %s, leg %u %s to %s: %s",
                        session.leader.ToString().c_str(), tank->GetName().c_str(), segment.name.c_str(), uint32(i + 1),
                        Text(segment.anchors[i]).c_str(), Text(segment.anchors[i + 1]).c_str(), why.c_str());
                    return Reply(chat, std::string("The route check failed in ") + segment.name + " (leg " + std::to_string(i + 1) +
                        ": " + why + "). Dungeon Clear did not start.");
                }
                path.insert(path.end(), path.empty() ? leg->begin() : leg->begin() + 1, leg->end());
            }
            session.paths.push_back(Sample(path));
        }
        session.segment = Locate(session, At(*tank), 0, *map);
        if (session.segment >= route->segments.size())
            return Reply(chat, "Nothing is left to clear on this route.");
        if (!OnRoute(session, At(*tank)))
            return Reply(chat, "Bring the party onto the supported route first (the dungeon entrance works).");

        LastRun.erase(session.leader);
        auto inserted = Sessions.emplace(session.leader, std::move(session));
        Session& active = inserted.first->second;
        Control(active);
        active.safe = At(*tank);
        Enter(active, State::Rest);
        Tell(active, std::string("started on ") + route->name + ". " + tank->GetName() + " leads, starting with " +
            active.Current().name + "; " + PullDescription(*tank) + ". Use .legends dungeon status, pause, resume or stop.");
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
            // An alive boss, and a door or event not yet done, are gates: the run never starts past them.
            bool const gate = segment.kind == SegmentKind::Boss ? FindBoss(map, segment.boss) && FindBoss(map, segment.boss)->IsAlive() :
                segment.kind == SegmentKind::Path ? false : !Waiting(session, segment, map, at).empty();
            std::vector<Point> const& points = session.paths[i];
            float distance = HasSpots(segment) ? Distance2d(at, segment.tankSpot) :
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
        if (HasSpots(segment))
            return Distance2d(at, segment.tankSpot) <= 60.0f;
        if (segment.kind == SegmentKind::Wait)
        {
            // A wait without spots holds where the previous section ended.
            std::optional<Point> const end = SectionEnd(session, session.segment);
            return !end || Distance2d(at, *end) <= 60.0f;
        }
        std::vector<Point> const& points = session.paths[session.segment];
        return !points.empty() && Distance2d(at, points[Nearest(points, at)]) <= 40.0f;
    }

    // Where the sections before `index` leave the party, if any section does.
    std::optional<Point> SectionEnd(Session& session, size_t index)
    {
        while (index-- > 0)
        {
            Segment const& before = session.route->segments[index];
            if (HasSpots(before))
                return before.partySpot;
            if (!session.paths[index].empty())
                return session.paths[index].back();
        }
        return std::nullopt;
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
                if (!Controlled(*leader, player))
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
            // A combat "stay" on the tank keeps it from every pack: a player's "stay" order sets it with the
            // non-combat one, and GuardTank's own is saved with the bot's strategies when a run is cut off mid-pull
            // (staging Dec 14: after a stopped run the tank held still in every later fight). Off for the run; a
            // player's order comes back on release, a leftover of ours does not.
            member.combatStay = false;
            if (member.tank && ai->HasStrategy("stay", BOT_STATE_COMBAT))
            {
                member.combatStay = ai->HasStrategy("stay", BOT_STATE_NON_COMBAT);
                ai->ChangeStrategy("-stay", BOT_STATE_COMBAT);
                TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: %s had a combat stay (%s); off for the run", session.leader.ToString().c_str(),
                    member.name.c_str(), member.combatStay ? "a stay order, restored afterwards" : "a leftover, dropped");
            }
            // Dungeon Clear owns out-of-combat movement: besides follow and stay, the strategies that walk a bot
            // somewhere on its own (to a corpse, a herb, a quest giver, a random spot) would replace its moves.
            member.suspended.clear();
            for (char const* strategy : SuspendedStrategies)
                if (ai->HasStrategy(strategy, BOT_STATE_NON_COMBAT))
                {
                    ai->ChangeStrategy(std::string("-") + strategy, BOT_STATE_NON_COMBAT);
                    member.suspended.push_back(strategy);
                }
            member.controlled = true;
            member.failures = 0;
        }
    }

    void Release(Session& session)
    {
        TankStay(session, false, "released");
        ClearMarks(session);
        session.holds.clear();
        for (Member& member : session.members)
        {
            Player* player = member.bot ? Bot(&member) : nullptr;
            if (player)
                Halt(*player, member);
            PlayerbotAI* ai = player ? GET_PLAYERBOT_AI(player) : nullptr;
            if (ai && member.rtiCc)
                ai->GetAiObjectContext()->GetValue<std::string>("rti cc")->Set(*member.rtiCc);
            member.rtiCc.reset();
            if (ai && member.controlled)
            {
                for (std::string const& strategy : member.suspended)
                    if (!ai->HasStrategy(strategy, BOT_STATE_NON_COMBAT))
                        ai->ChangeStrategy("+" + strategy, BOT_STATE_NON_COMBAT);
                member.suspended.clear();
                if (member.combatStay && !ai->HasStrategy("stay", BOT_STATE_COMBAT))
                    ai->ChangeStrategy("+stay", BOT_STATE_COMBAT);
                member.combatStay = false;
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
        auto respec = Respecs.find(leader);
        if (respec != Respecs.end())
        {
            if (session.Find(respec->second.bot))
                Tell(session, respec->second.name + " is still in its tank specialization. To switch it back, whisper it: " +
                    respec->second.back);
            Respecs.erase(respec);
        }
        Sessions.erase(leader);
    }

    // Tank specialization of a class, and the playerbot premade name that selects it.
    static std::optional<std::pair<ChrSpecializationEntry const*, std::string>> TankSpec(uint8 playerClass)
    {
        for (uint32 id : {uint32(SPEC_WARRIOR_PROTECTION), uint32(SPEC_PALADIN_PROTECTION), uint32(SPEC_DEATH_KNIGHT_BLOOD),
            uint32(SPEC_MONK_BREWMASTER), uint32(SPEC_DRUID_GUARDIAN)})
            if (ChrSpecializationEntry const* entry = sChrSpecializationStore.LookupEntry(id))
                if (entry->classId == playerClass && entry->TabPage < MAX_SPECIALIZATIONS - 1 &&
                    !sPlayerbotAIConfig->premadeSpecName[playerClass][entry->TabPage].empty())
                    return std::make_pair(entry, sPlayerbotAIConfig->premadeSpecName[playerClass][entry->TabPage]);
        return std::nullopt;
    }

    static std::string SpecName(Player& player)
    {
        ChrSpecializationEntry const* entry = sChrSpecializationStore.LookupEntry(uint32(player.GetSpecialization()));
        return entry && entry->Name ? std::string(entry->Name) : std::string("no specialization");
    }

    static bool HasShield(Player& player)
    {
        Item* item = player.GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND);
        ItemTemplate const* proto = item ? item->GetTemplate() : nullptr;
        return proto && proto->Class == ITEM_CLASS_ARMOR && proto->SubClass == ITEM_SUBCLASS_ARMOR_SHIELD;
    }

    // Why this bot cannot be switched to tanking now, or empty.
    static std::string RespecProblem(Player& bot)
    {
        if (!CanTankClass(bot.GetClass()) || !TankSpec(bot.GetClass()))
            return bot.GetName() + " cannot tank (only warriors, paladins, death knights, monks and druids can).";
        if (bot.GetLevel() < 10)
            return bot.GetName() + " is below level 10 and cannot choose a specialization.";
        if (!bot.IsAlive() || bot.IsInCombat())
            return bot.GetName() + " must be alive and out of combat.";
        if ((bot.GetClass() == CLASS_WARRIOR || bot.GetClass() == CLASS_PALADIN) && !HasShield(bot))
            return bot.GetName() + " has no shield equipped; a Protection " + (bot.GetClass() == CLASS_WARRIOR ? "warrior" : "paladin") +
                " needs one to tank. Equip one first.";
        return {};
    }

    // The start reply when the party has no bot tank: name a bot that could switch, or say what to do instead.
    std::string NoTank(Session& session)
    {
        std::string blocked;
        for (Member const& member : session.members)
        {
            Player* bot = member.bot ? ObjectAccessor::FindPlayer(member.guid) : nullptr;
            if (!bot || !CanTankClass(bot->GetClass()))
                continue;
            std::string const problem = RespecProblem(*bot);
            if (problem.empty())
                return "Dungeon Clear needs a bot tank. " + bot->GetName() + " (" + SpecName(*bot) + ") can switch to " +
                    TankSpec(bot->GetClass())->first->Name + ": use .legends dungeon start respec " + bot->GetName() + ".";
            if (blocked.empty())
                blocked = " " + problem;
        }
        return "Dungeon Clear needs a bot tank, and no bot in the party can switch to tanking now." + blocked +
            " Recruit a tank with .legends recruit before entering (it works outdoors), or lead the run yourself.";
    }

    bool Respec(ChatHandler& chat, Player& leader, std::string const& name, bool confirm)
    {
        Group* group = leader.GetGroup();
        if (!NormalParty(group) || !group->IsLeader(leader.GetGUID()))
            return Reply(chat, "Dungeon Clear needs you to lead a normal party (not a raid, battleground or dungeon finder group).");
        Player* bot = nullptr;
        for (auto const& slot : group->GetMemberSlots())
            if (Player* member = ObjectAccessor::FindPlayer(slot.guid))
                if (member != &leader && member->GetName().size() == name.size() &&
                    std::equal(name.begin(), name.end(), member->GetName().begin(),
                        [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); }))
                    bot = member;
        PlayerbotAI* ai = Controlled(leader, bot);
        if (!ai)
            return Reply(chat, name + " is not a bot you control in your party.");
        if (PlayerBotSpec::IsTank(bot, true))
            return Reply(chat, bot->GetName() + " already tanks (" + SpecName(*bot) + "). Use .legends dungeon start.");
        std::string const problem = RespecProblem(*bot);
        if (!problem.empty())
            return Reply(chat, problem);
        auto const tank = TankSpec(bot->GetClass());
        // A second talent group that is already the tank spec is switched to instead of relearned.
        std::optional<uint8> group2;
        if (bot->GetSpecsCount() > 1)
            for (uint8 spec = 0; spec < bot->GetSpecsCount(); ++spec)
                if (spec != bot->GetActiveSpec() && bot->GetTalentSpecialization(spec) == tank->first->Id)
                    group2 = spec;
        std::string const how = group2 ? "talents switch " + std::to_string(*group2 + 1) : "talents spec " + tank->second;
        std::string const previous = SpecName(*bot);
        ChrSpecializationEntry const* current = sChrSpecializationStore.LookupEntry(uint32(bot->GetSpecialization()));
        std::string back = group2 ? "talents switch " + std::to_string(bot->GetActiveSpec() + 1) :
            current && current->TabPage < MAX_SPECIALIZATIONS - 1 && !sPlayerbotAIConfig->premadeSpecName[bot->GetClass()][current->TabPage].empty() ?
            "talents spec " + sPlayerbotAIConfig->premadeSpecName[bot->GetClass()][current->TabPage] : "talents spec list";
        if (!confirm)
            return Reply(chat, group2 ?
                bot->GetName() + " will switch to its second talent group (" + tank->first->Name + "). Its current " + previous +
                    " talents stay in the other group. Run .legends dungeon start respec " + bot->GetName() + " confirm to go ahead." :
                bot->GetName() + " will change from " + previous + " to " + tank->first->Name + ", replacing its current talents. "
                    "Run .legends dungeon start respec " + bot->GetName() + " confirm to go ahead.");
        ai->DoSpecificAction("talents", Event("talents", how.substr(8), &leader), true);
        if (!PlayerBotSpec::IsTank(bot, true))
            return Reply(chat, bot->GetName() + " did not switch to " + tank->first->Name + ". Check its reply, or whisper it: " + how);
        Respecs[leader.GetGUID()] = {bot->GetGUID(), bot->GetName(), back};
        TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: %s switched from %s to %s (%s)", leader.GetGUID().ToString().c_str(),
            bot->GetName().c_str(), previous.c_str(), tank->first->Name, how.c_str());
        return Reply(chat, bot->GetName() + " now tanks as " + tank->first->Name + ". Use .legends dungeon start. Afterwards, to switch it back, "
            "whisper it: " + back);
    }

    static void Enter(Session& session, State state)
    {
        session.state = state;
        session.since = Clock::now();
        session.waiting.clear();
        session.firstCast.reset();
        session.outOfReachSince.reset();
        session.travelLeg.reset();
        session.join.reset();
        session.idleCombatSince.reset();
        session.idleLogged = false;
        session.unplannedHolds = false;
        session.unplannedCount = 0;
        session.joined.clear();
        if (state == State::Plan)
            session.deferred.clear();
    }

    static void Halt(Player& bot, Member& member)
    {
        // A bot stepping off a ledge (drop) lands first; stopped in the air it would hang there.
        if (member.dropped && member.spline && *member.spline == bot.movespline->GetId() && !bot.movespline->Finalized())
            return;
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
        {
            TC_LOG_DEBUG("server.legends", "Dungeon Clear: %s made no progress for 30 seconds toward %s from %s", bot.GetName().c_str(),
                Text(destination).c_str(), Text(At(bot)).c_str());
            return Move::Failed;  // rooted, stunned or kept off its path
        }
        if (member.spline && *member.spline == bot.movespline->GetId() && !bot.movespline->Finalized())
            return Move::Moving;
        if (!bot.IsAlive() || bot.HasUnitState(UNIT_STATE_ROOT | UNIT_STATE_STUNNED) || bot.IsNonMeleeSpellCasted(false))
            return Move::Moving;
        uint32 unitState = 0;
        for (uint32 bit = 0; bit < 32; ++bit)
            if (bot.HasUnitState(1u << bit))
                unitState |= 1u << bit;
        if (member.spline)
            TC_LOG_DEBUG("server.legends", "Dungeon Clear: %s stopped short of %s at %s (try %u): spline %s, stand %u, motion %u, "
                "unit state 0x%X, eating %d, drinking %d, combat %d", bot.GetName().c_str(), Text(destination).c_str(),
                Text(At(bot)).c_str(), uint32(member.failures + 1), *member.spline == bot.movespline->GetId() ? "ours, finished" :
                "replaced", uint32(bot.GetStandState()), uint32(bot.GetMotionMaster()->GetCurrentMovementGeneratorType()),
                unitState, bot.HasAuraType(SPELL_AURA_MOD_REGEN), bot.HasAuraType(SPELL_AURA_MOD_POWER_REGEN), bot.IsInCombat());
        if (member.spline && ++member.failures > 3)
        {
            TC_LOG_DEBUG("server.legends", "Dungeon Clear: %s keeps stopping short of %s, at %s", bot.GetName().c_str(),
                Text(destination).c_str(), Text(At(bot)).c_str());
            return Move::Failed;
        }
        std::optional<std::vector<Point>> path;
        std::string why;
        if (walk && !member.spline)
            path = *walk;
        else
            path = Walk(bot, At(bot), destination, 250.0f, &why, std::max(2.0f, tolerance + 1.0f));
        if (!path && Ticking)
            if (std::optional<Point> back = WayBack(bot, *Ticking))
            {
                // Off the connected navmesh (chased a unit into a pool cut off by a ledge, say): no path starts here,
                // so the bot goes straight back to the nearest route point in sight, as a player would.
                TC_LOG_DEBUG("server.legends", "Dungeon Clear: %s has no path to %s from %s (%s); back onto the route at %s",
                    bot.GetName().c_str(), Text(destination).c_str(), Text(At(bot)).c_str(), why.c_str(), Text(*back).c_str());
                path = std::vector<Point>{At(bot), *back};
            }
        if (!path)
        {
            if (++member.failures <= 3)
                return Move::Moving;
            // A bot that ended up off the navmesh (knocked into a corner of Shadowfang Keep's stairs, staging Dec 13: "no
            // navmesh path (type 4)" from where it stood, and no route point in sight) blinks to where it was going, as
            // playerbots do to reach their master. Never the tank, and never into a fight.
            if (!member.tank && !bot.IsInCombat() && Distance(At(bot), destination) < 60.0f &&
                (!member.blinkedAt || now - *member.blinkedAt > 60s))
            {
                TC_LOG_INFO("server.legends", "Dungeon Clear: %s has no path to %s from %s (%s); moved there", bot.GetName().c_str(),
                    Text(destination).c_str(), Text(At(bot)).c_str(), why.c_str());
                member.blinkedAt = now;
                member.failures = 0;
                bot.NearTeleportTo(destination.x, destination.y, destination.z, bot.GetOrientation());
                return Move::Moving;
            }
            TC_LOG_DEBUG("server.legends", "Dungeon Clear: %s has no path to %s from %s: %s", bot.GetName().c_str(),
                Text(destination).c_str(), Text(At(bot)).c_str(), why.c_str());
            return Move::Failed;
        }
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

    // The nearest point of the route within 15 yards that the bot can see, if it is not already on the route.
    static std::optional<Point> WayBack(Player& bot, std::vector<std::vector<Point>> const& paths)
    {
        Point const at = At(bot);
        std::optional<Point> best;
        float bestDistance = 15.0f;
        for (std::vector<Point> const& points : paths)
            for (Point const& p : points)
            {
                float const distance = Distance(at, p);
                if (distance < 2.0f)
                    return std::nullopt;
                if (distance < bestDistance && bot.GetMap()->isInLineOfSight(at.x, at.y, at.z + 2.0f, p.x, p.y, p.z + 2.0f,
                        bot.GetPhaseMask(), VMAP::ModelIgnoreFlags::Nothing))
                {
                    best = p;
                    bestDistance = distance;
                }
            }
        return best;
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
        // ...both ways. A shifted spot off the walkable floor can count as reached from the spot (the path ends within two
        // yards of it) while a path starting there begins on another piece of the navmesh. On the Deadmines' Ironclad
        // Cove dock (staging, Dec 14) such a spot was 3.3 yards from the nearest polygon, which belongs to a separate piece
        // of the navmesh: a mage that had no path to it was moved there, had no path to anywhere else, and the run paused
        // "(stuck?)".
        if (step && !Walk(bot, step->back(), spot, 8.0f))
            step.reset();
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
                if (member.tank)
                {
                    bool known = false, ready = false;
                    for (uint32 spell : TankCooldowns(player->GetClass()))
                        if (player->HasSpell(spell))
                        {
                            known = true;
                            ready = ready || player->GetSpellHistory()->IsReady(spell);
                        }
                    vitals.braced = !known || ready;
                }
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

    // A civilian (CREATURE_FLAG_EXTRA_CIVILIAN) starts no fight and answers no call for help (Creature::CanStartAttack,
    // CanAssistTo): out of combat it is no threat to plan around. The Deadmines' Mine Bunny, a hostile elite standing
    // among the goblin foundry's Overseers, turned down every pull there (staging, Dec 14: "walk passes unit Mine Bunny
    // at 23 yd"), so the foundry was left alone and met in unplanned fights that killed the tank or the party.
    static bool Harmless(Creature const* creature)
    {
        return creature->IsCivilian() && !creature->IsInCombat();
    }

    // Hostile spawned units on the current part of the instance.
    std::vector<Mob> Collect(Session& session, Player& tank, std::map<uint64, Creature*>& handles, std::string* excluded = nullptr)
    {
        Segment const& segment = session.Current();
        std::vector<Mob> mobs;
        for (auto const& entry : tank.GetMap()->GetCreatureBySpawnIdStore())
        {
            Creature* creature = entry.second;
            // Stunned out of combat is a scripted pose (Foe Reaper 5000 "off line"), not a unit that could join a fight.
            // A unit fighting another creature (the Stockade's rioting prisoners and the guards) is no fight of the party's
            // yet: it is planned like anyone else.
            if (!creature)
                continue;
            Unit const* victim = creature->IsInCombat() ? creature->GetVictim() : nullptr;
            bool const busy = creature->IsInCombat() && (!victim || victim->GetTypeId() == TYPEID_PLAYER || victim->IsControlledByPlayer());
            if (!creature->IsInWorld() || !creature->IsAlive() || busy || Harmless(creature) ||
                creature->HasReactState(REACT_PASSIVE) || creature->HasUnitState(UNIT_STATE_STUNNED) ||
                !tank.InSamePhase(creature) || tank.GetDistance2d(creature) > 160.0f ||
                !creature->IsHostileTo(&tank) || !tank.IsValidAttackTarget(creature, nullptr, nullptr, true))
            {
                // Debug: hostile units near the tank that the planner does not see, and why.
                if (excluded && creature->IsInWorld() && creature->IsAlive() && creature->IsHostileTo(&tank) &&
                    tank.GetDistance2d(creature) < 60.0f)
                    *excluded += " " + creature->GetName() + "/" + std::to_string(creature->GetSpawnId()) +
                        (busy ? (victim ? " fighting " + victim->GetName() : std::string(" in combat, no victim")) : "") +
                        (creature->HasReactState(REACT_PASSIVE) ? " passive" : "") + (Harmless(creature) ? " civilian" : "") +
                        (creature->HasUnitState(UNIT_STATE_STUNNED) ? " stunned" : "") +
                        (!tank.IsValidAttackTarget(creature, nullptr, nullptr, true) ? " not attackable" : "");
                continue;
            }
            uint64 const id = creature->GetGUID().GetRawValue();
            Mob mob;
            mob.id = id;
            mob.pos = At(*creature);
            LiquidData liquid;
            if (tank.GetMap()->GetLiquidStatus(creature->GetPhaseMask(), mob.pos.x, mob.pos.y, mob.pos.z, MAP_ALL_LIQUIDS,
                    &liquid) == LIQUID_MAP_UNDER_WATER)
                PlanFromSurface(mob, liquid.level);
            // Units left alone are no pull targets any more, but walks to other pulls must still keep clear of them.
            mob.target = !session.skipped.count(id) && !session.deferred.count(id) &&
                std::find(segment.entries.begin(), segment.entries.end(), creature->GetEntry()) != segment.entries.end();
            mob.avoid = std::find(segment.avoid.begin(), segment.avoid.end(), creature->GetEntry()) != segment.avoid.end();
            // What the server checks before a creature attacks: its attack distance (shorter against a higher-level
            // tank) plus both bodies' sizes (WorldObject::_IsWithinDist).
            mob.aggro = creature->GetAttackDistance(&tank) + creature->GetObjectSize() + tank.GetObjectSize();
            mob.elite = creature->isElite();
            for (size_t c = 0; c < session.casters.size(); ++c)
                if ((session.casters[c].spell.types & creature->GetCreatureTypeMask()))
                    if (SpellInfo const* info = sSpellMgr->GetSpellInfo(session.casters[c].spell.spell);
                        info && !creature->IsImmunedToSpell(info, ~0u))
                        mob.ccBy |= 1u << c;
            mobs.push_back(mob);
            handles[id] = creature;
        }
        return mobs;
    }

    Rules RulesFor(Segment const& segment)
    {
        Rules rules;
        rules.corridor = segment.corridor;
        if (segment.minPull > 0.0f)
            rules.minThrow = segment.minPull;
        return rules;
    }

    // Spots on the route in pull range, then spots straight back toward the tank.
    // Line of sight from a spot to a unit: two yards up on both ends, and also the two lines the server checks for the
    // tank's spells from there, which run lower. Casting (Spell::CheckCast, the tank's IsWithinLOSInMap): from the tank's
    // collision height to the unit's hit sphere. Hitting (Spell::CheckEffectTarget, the unit's IsWithinLOSInMap): from
    // that hit sphere point to the tank's feet plus the unit's own collision height. Ragefire Chasm's first hound room
    // (staging, Dec 12): a hump between the route and the second pack cleared the first line but not the others, so
    // Taunt was refused, or cast and never applied, at every planned spot.
    static bool Sight(Player& tank, Point const& spot, Mob const& mob, Creature const* creature)
    {
        Map* map = tank.GetMap();
        uint32 const phase = tank.GetPhaseMask();
        Point const body = Body(mob);
        if (!map->isInLineOfSight(spot.x, spot.y, spot.z + 2.0f, body.x, body.y, body.z + 2.0f, phase,
                VMAP::ModelIgnoreFlags::Nothing))
            return false;
        if (!creature)
            return true;
        float const eyes = spot.z + tank.GetCollisionHeight();
        float x, y, z;
        creature->GetHitSpherePointFor({spot.x, spot.y, eyes}, x, y, z);
        return map->isInLineOfSight(spot.x, spot.y, eyes, x, y, z, phase, VMAP::ModelIgnoreFlags::Nothing) &&
            map->isInLineOfSight(x, y, z, spot.x, spot.y, spot.z + creature->GetCollisionHeight(), phase,
                VMAP::ModelIgnoreFlags::Nothing);
    }

    // With `awayFrom`, only spots at least WakeDistance from that point (see DoPlan: the last unit of a clear section).
    std::vector<Candidate> Spots(Session& session, Player& tank, Mob const& mob, Creature const* creature, Rules const& rules,
        std::string* dropped = nullptr, Point const* awayFrom = nullptr)
    {
        std::vector<Point> const& route = session.paths[session.segment];
        Point const from = At(tank);
        std::vector<std::pair<float, Candidate>> spots;
        auto const away = [awayFrom](Point const& spot) { return !awayFrom || Distance2d(spot, *awayFrom) >= WakeDistance; };
        for (size_t k = 0; k < route.size(); ++k)
        {
            float const range = Distance2d(route[k], mob.pos);
            if (range >= rules.minThrow + 0.5f && Reach(route[k], mob) <= rules.maxThrow - 0.5f &&
                std::fabs(route[k].z - mob.pos.z) <= 6.0f && away(route[k]))
            {
                Candidate candidate;
                candidate.key = uint32(k);
                candidate.spot = route[k];
                spots.emplace_back(Distance2d(from, route[k]), candidate);
            }
        }
        float const apart = Distance2d(from, mob.pos);
        if (apart > 1.0f)
            for (float radius : {26.0f, 23.0f})
            {
                Point spot{mob.pos.x + (from.x - mob.pos.x) / apart * radius, mob.pos.y + (from.y - mob.pos.y) / apart * radius, mob.pos.z};
                spot.z = tank.GetMap()->GetHeight(tank.GetPhaseMask(), spot.x, spot.y, spot.z + 4.0f);
                if (spot.z > INVALID_HEIGHT && away(spot))
                {
                    Candidate candidate;
                    candidate.key = 100000u + uint32(radius);
                    candidate.spot = spot;
                    spots.emplace_back(Distance2d(from, spot), candidate);
                }
            }
        // Kept away from a point, the route may offer nothing: spots all round the unit too.
        if (awayFrom)
            for (float radius : {21.0f, 24.0f, 27.0f})
                for (uint32 a = 0; a < 24; ++a)
                {
                    float const angle = float(a) * float(M_PI) / 12.0f;
                    Point spot{mob.pos.x + std::cos(angle) * radius, mob.pos.y + std::sin(angle) * radius, mob.pos.z};
                    spot.z = tank.GetMap()->GetHeight(tank.GetPhaseMask(), spot.x, spot.y, spot.z + 4.0f);
                    if (spot.z > INVALID_HEIGHT && std::fabs(spot.z - mob.pos.z) <= 6.0f && away(spot) &&
                        Reach(spot, mob) <= rules.maxThrow - 0.5f)
                    {
                        Candidate candidate;
                        candidate.key = 200000u + uint32(radius) * 100u + a;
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
            // Spots without sight of the target (on a ramp below it, say) never pull: drop them before they use up
            // the walks, so spots further along the route still get their turn.
            if (!Sight(tank, candidate.spot, mob, creature))
            {
                if (dropped)
                    *dropped += " [" + Text(candidate.spot) + " no sight]";
                continue;
            }
            float const straight = Distance(from, candidate.spot);
            std::string why;
            std::optional<std::vector<Point>> walk = straight < 1.0f ? std::optional<std::vector<Point>>(std::vector<Point>{from, from}) :
                Walk(tank, from, candidate.spot, straight * 2.0f + 15.0f, &why);
            if (!walk)
            {
                if (dropped)
                    *dropped += " [" + Text(candidate.spot) + " no walk: " + why + "]";
                continue;
            }
            candidate.spot = walk->back();
            candidate.walk = Sample(*walk);
            candidates.push_back(std::move(candidate));
        }
        return candidates;
    }

    void NextSegment(Session& session)
    {
        session.wakesNext.reset();
        session.uses = 0;
        session.objectChanged = false;
        session.rejected.clear();
        session.noSpotRounds.clear();
        session.noPlanSince.reset();
        session.plan.reset();
        session.nudged.clear();
        if (++session.segment >= session.route->segments.size())
        {
            // A route that ends with a boss runs the whole dungeon: its last boss is done.
            bool const complete = CompletesDungeon(*session.route);
            std::string const result = (complete ? std::string("dungeon complete, ") : std::string("finished ")) +
                session.route->name + ". Pulls: " + std::to_string(session.pulls) + ".";
            LastRun[session.leader] = result;
            End(session, result + " Your bots follow you again.");
            return;
        }
        Tell(session, std::string("moving on to ") + session.Current().name + ".");
        Enter(session, State::Plan);
    }

    void Tick(Session& session, Clock::time_point now)
    {
        struct Scope
        {
            std::vector<std::vector<Point>> const*& slot;
            ~Scope() { slot = nullptr; }
        } const scope{Ticking};
        Ticking = &session.paths;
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
            // The planned pack came early (a bot walking to the party spot drew it, staging Dec 13 in the Stockade's
            // gnoll cells): its crowd control still applies.
            if (session.state == State::Approach && !session.holds.empty() && session.marks.empty())
                MarkHolds(session, *tank);
            TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: unplanned fight while %s: %s", session.leader.ToString().c_str(),
                Name(session.state), Attackers(session).c_str());
            Enter(session, State::Fight);
            GuardTank(session, *tank, now);
            return;
        }
        GuardTank(session, *tank, now);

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
            case State::Use:
            case State::Hold: DoWait(session, *tank, *tankMember, *map, now); break;
            case State::Drop: DoDrop(session, *tank, *tankMember, now); break;
            case State::Paused: break;
        }
    }

    void DoRest(Session& session, Player& tank, Clock::time_point now)
    {
        // After a fight the tank goes back to the last spot the planner cleared and the party
        // regroups there: where a fight ends can be inside another pack's or a boss's reach.
        Point const camp = session.safe ? *session.safe : At(tank);
        // At a boss the tank holds the tank spot and the party waits at the party spot, out of the boss's reach.
        Segment const& segment = session.Current();
        Point const partyCamp = HasSpots(segment) && segment.kind != SegmentKind::Drop && session.safe &&
            Distance(*session.safe, segment.tankSpot) < 1.0f ? segment.partySpot : camp;
        Member* tankMember = session.Tank();
        bool scattered = Distance(At(tank), camp) > 4.0f;
        for (Member const& member : session.members)
            if (Player* player = member.bot && !member.tank ? Bot(&member) : nullptr)
                scattered |= player->IsAlive() && (member.destination || Distance(At(*player), partyCamp) > 15.0f);
        if (scattered && tankMember)
        {
            bool failed = false;
            bool const party = Gather(session, partyCamp, failed);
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
        // The boss bar (and the wait for the tank's cooldowns) only while the boss is still ahead: the rest after its
        // fight, before Plan finds it dead, is an ordinary one.
        bool bossAhead = false;
        if (session.Current().kind == SegmentKind::Boss)
            if (Creature* boss = FindBoss(*tank.GetMap(), session.Current().boss))
                bossAhead = boss->IsAlive();
        switch (Rested(Party(session), waited, bossAhead))
        {
            case Rest::Ready:
                Enter(session, State::Plan);
                break;
            case Rest::Waiting:
                session.waiting = "waiting for health and mana";
                break;
            case Rest::Bracing:
                if (session.waiting.find("cooldowns") == std::string::npos)
                    Tell(session, "waiting for " + tank.GetName() + "'s defensive cooldowns before " + session.Current().name +
                        " (up to three minutes).");
                session.waiting = "waiting for the tank's defensive cooldowns";
                break;
            case Rest::Stalled:
                Pause(session, "The party is not recovering health or mana.");
                break;
        }
    }

    void DoPlan(Session& session, Player& tank, Map& map, Clock::time_point now)
    {
        Segment const& segment = session.Current();
        session.bodyPull = KnownOpeners(tank).empty();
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
                Tell(session, Defeated(segment.name));
                NextSegment(session);
                return;
            }
            Enter(session, Distance(At(tank), segment.tankSpot) <= 3.0f ? State::BossWait : State::BossSetup);
            return;
        }
        if (segment.kind == SegmentKind::Interact || segment.kind == SegmentKind::Wait)
        {
            if (Waiting(session, segment, map, At(tank)).empty())
            {
                Tell(session, std::string(segment.name) + ": done.");
                NextSegment(session);
                return;
            }
            if (HasSpots(segment) && Distance(At(tank), segment.tankSpot) > 3.0f)
            {
                Enter(session, State::BossSetup);  // take the tank and party spots, rest there, then come back here
                return;
            }
            Enter(session, segment.kind == SegmentKind::Interact ? State::Use : State::Hold);
            return;
        }
        if (segment.kind == SegmentKind::Drop)
        {
            session.dropSince.reset();
            Enter(session, State::Drop);
            return;
        }
        if (now < session.nextPlan)
            return;
        session.nextPlan = now + 2s;

        std::vector<Point> const& route = session.paths[session.segment];
        if (!route.empty())
        {
            // An interact or wait spot beside the route, or a resume, can leave the party off this section's path:
            // walk back onto it (ground already cleared) before planning pulls from it.
            Point const join = route[Nearest(route, At(tank))];
            if (Distance2d(At(tank), join) > 25.0f)
            {
                Enter(session, State::Travel);
                session.join = join;
                return;
            }
        }
        Rules rules = RulesFor(segment);
        rules.bodyPull = session.bodyPull;
        session.casters = Casters(session);
        std::map<uint64, Creature*> handles;
        std::string excluded;
        std::vector<Mob> const mobs = Collect(session, tank, handles, &excluded);
        // A clear section whose next section's boss is asleep (stunned, or not attackable) when it begins is what wakes
        // that boss (the Deadmines' Defias Watchers and Foe Reaper 5000). Not a section before a boss that is awake all
        // along (the Stockade's Hogger's room).
        Creature* const nextBoss = segment.clear && session.segment + 1 < session.route->segments.size() &&
            session.route->segments[session.segment + 1].kind == SegmentKind::Boss ?
            FindBoss(*tank.GetMap(), session.route->segments[session.segment + 1].boss) : nullptr;
        if (!session.wakesNext && nextBoss)
            session.wakesNext = nextBoss->IsAlive() && (nextBoss->HasUnitState(UNIT_STATE_STUNNED) ||
                !tank.IsValidAttackTarget(nextBoss));
        bool const wakesBoss = session.wakesNext.value_or(false) && nextBoss && nextBoss->IsAlive();
        if (Targets(mobs, route, rules).empty())
        {
            session.noPlanSince.reset();
            // Once that boss is awake, the section walks no further: the rest of its path may pass the boss (the
            // Deadmines' foundry floor runs round the Foe Reaper 5000), and the boss section takes its own spots.
            if (wakesBoss && HasSpots(session.route->segments[session.segment + 1]) &&
                !nextBoss->HasUnitState(UNIT_STATE_STUNNED) && tank.IsValidAttackTarget(nextBoss))
            {
                HaltAll(session);
                NextSegment(session);
                return;
            }
            Enter(session, State::Travel);
            return;
        }
        std::vector<uint64_t> unplannable;
        auto const handle = [&](Mob const& mob) -> Creature const*
        {
            auto const found = handles.find(mob.id);
            return found == handles.end() ? nullptr : found->second;
        };
        // The last unit a section must clear wakes the boss of the next section: the Deadmines' Foe Reaper 5000 comes on
        // line when its fourth Defias Watcher dies and attacks whoever stands near. Staging (Dec 14, level 18): in every
        // run the last Watcher was pulled from 4 yards beside the Reaper, so the boss fight began unplanned with the
        // party around it, and once it wiped the party. The last unit is pulled from a spot WakeDistance or more from
        // that boss (on the route, or anywhere round the unit) when there is one, and the boss is then pulled from its
        // own spots. The route orders its units so that the last one has such a spot on the side of the boss's spots.
        std::optional<Point> wakes;
        if (wakesBoss && Targets(mobs, route, rules).size() == 1)
            wakes = At(*nextBoss);
        auto const spotsFor = [&](Mob const& mob, std::string* dropped)
        {
            if (wakes)
            {
                // The party waits back along the tank's walk (MakePlan): there too, out of the boss's reach.
                std::vector<Candidate> away = Spots(session, tank, mob, handle(mob), rules, dropped, &*wakes);
                away.erase(std::remove_if(away.begin(), away.end(), [&](Candidate const& candidate)
                {
                    float const length = Length(candidate.walk);
                    return Distance2d(Along(candidate.walk, std::max(0.0f, length - rules.partyBack)), *wakes) < WakeDistance ||
                        Distance2d(Along(candidate.walk, std::max(0.0f, length - rules.holdBack)), *wakes) < WakeDistance;
                }), away.end());
                if (!away.empty())
                    return away;
            }
            return Spots(session, tank, mob, handle(mob), rules, dropped);
        };
        auto const candidates = [&](Mob const& mob) { return spotsFor(mob, nullptr); };
        auto const explained = [&](Mob const& mob, std::string* dropped) { return spotsFor(mob, dropped); };
        auto const lineOfSight = [&](Point const& spot, Mob const& mob) { return Sight(tank, spot, mob, handle(mob)); };
        auto const take = [&](Plan const& plan)
        {
            session.noPlanSince.reset();
            session.plan = plan;
            Creature* target = handles[plan.target];
            session.pullTarget = target->GetGUID();
            session.pullKey = plan.pull.key;
            ClearMarks(session);
            session.holds.clear();
            std::string held;
            for (auto const& [id, caster] : plan.crowdControl)
                if (handles.count(id) && caster < session.casters.size())
                {
                    session.holds.emplace_back(handles[id]->GetGUID(), caster);
                    held += " " + handles[id]->GetName() + "/" + std::to_string(handles[id]->GetSpawnId());
                }
            TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: plan %s (%u) pack %u%s%s from (%.1f, %.1f, %.1f) range %.1f walk %.1f%s%s",
                session.leader.ToString().c_str(), target->GetName().c_str(), target->GetSpawnId(), uint32(plan.pack.size()),
                plan.joined ? " (joined)" : "", plan.tight ? " (tight)" : plan.loose ? " (loose)" : "", plan.pull.spot.x, plan.pull.spot.y, plan.pull.spot.z,
                Distance2d(plan.pull.spot, At(*target)), Length(plan.pull.walk), held.empty() ? "" : ", held:", held.c_str());
            Enter(session, State::Approach);
        };
        if (std::optional<Plan> plan = Choose(mobs, route, rules, candidates, lineOfSight, session.rejected, &unplannable))
        {
            take(*plan);
            return;
        }
        for (uint64 id : unplannable)
            ++session.noSpotRounds[id];
        // Units far ahead that offer no clean pull yet (their walks pass units nearer the party, to be pulled first)
        // are tried again from closer: the party walks on toward them, to 35 yards short of the first (see DoTravel),
        // and plans again there. Left alone at once, they were never planned again, and the walk on met them in
        // unplanned fights: the Deadmines' Ironclad Cove (staging, Dec 14), where a patrolling Monstrous Parrot near the
        // door turned down every pull of the 24 units along the dock, and two of the Squallshaper and Pirate packs met
        // that way killed the tank.
        auto const far = [&](uint64 id) { return handles.count(id) && tank.GetDistance2d(handles[id]) > DeferRange; };
        if (!segment.clear && !unplannable.empty() && std::all_of(unplannable.begin(), unplannable.end(), far))
        {
            for (uint64 id : unplannable)
                session.deferred[id] = At(*handles[id]);
            TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %u units more than %.0f yards ahead have no clean pull yet; tried again from closer",
                session.leader.ToString().c_str(), uint32(unplannable.size()), DeferRange);
            session.noPlanSince.reset();
            return;
        }
        if (!session.noPlanSince)
        {
            session.noPlanSince = now;
            LogNoPlan(session, mobs, route, rules, handles, explained, lineOfSight);
            if (!excluded.empty())
                TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: not planned:%s", session.leader.ToString().c_str(), excluded.c_str());
        }
        session.waiting = "no clean pull spot yet";
        if (now - *session.noPlanSince < 30s)
            return;
        // Before leaving anything alone: packs whose spots block each other may be pulled together, and the loose
        // rules get their turn (see Choose).
        rules.joinPacks = true;
        if (std::optional<Plan> plan = Choose(mobs, route, rules, candidates, lineOfSight, session.rejected))
        {
            take(*plan);
            return;
        }
        // Units that never offered a usable spot (no line of sight, never reachable) are left alone.
        Rules loose = rules;
        loose.loose = true;
        LogNoPlan(session, mobs, route, loose, handles, explained, lineOfSight);
        // A section that must be cleared (an event needs these units dead: the Deadmines' Defias Watchers wake Foe
        // Reaper 5000) leaves nothing alone: the first unit along the route with any spot in reach and in sight is
        // pulled from there, whoever else comes along.
        if (segment.clear)
        {
            // On the routes that hold their ground, of every unit and spot, the one whose walk wakes the fewest idle units
            // (see Woken), the first along the route among equals; elsewhere the first along the route. Staging, the
            // Stockade's north cells (Dec 14-15, ten runs at level 27): the first unit along the route was a Riverpaw
            // Shaman in a cell, pulled from the corridor right in front of the facing cell, and the walk there woke that
            // cell and a Looter beside it every time; four of the ten runs went wrong in that fight (a mage died, three
            // stalled). The cells' walls hide most of the corridor from the units inside.
            bool const fewest = HoldsGround(session);
            std::optional<Plan> best;
            std::vector<size_t> bestWoken;
            for (size_t i : Targets(mobs, route, loose))
            {
                for (Candidate const& candidate : candidates(mobs[i]))
                    if (InReach(candidate, mobs[i], loose) && lineOfSight(candidate.spot, mobs[i]) &&
                        !session.rejected.count({mobs[i].id, candidate.key}))
                    {
                        std::vector<size_t> const pack = PackOf(mobs, i, loose);
                        std::vector<size_t> woken = fewest ? Woken(tank, mobs, handles, candidate.walk, pack, loose,
                            best ? bestWoken.size() : SIZE_MAX) : std::vector<size_t>{};
                        if (!best || woken.size() < bestWoken.size())
                        {
                            best = MakePlan(mobs, i, pack, candidate, loose);
                            best->loose = true;
                            bestWoken = std::move(woken);
                        }
                        if (!fewest || bestWoken.empty())
                            break;
                    }
                if (best && (!fewest || bestWoken.empty()))
                    break;
            }
            if (best)
            {
                std::string wakes;
                if (fewest)
                {
                    wakes = " (the walk wakes " + std::to_string(bestWoken.size()) + (bestWoken.empty() ? "" : ":");
                    for (size_t j : bestWoken)
                        wakes += " " + handles[mobs[j].id]->GetName() + "/" + std::to_string(handles[mobs[j].id]->GetSpawnId());
                    wakes += ")";
                }
                TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: %s must be cleared; pulling %s regardless of the units nearby%s",
                    session.leader.ToString().c_str(), segment.name.c_str(), handles[best->target]->GetName().c_str(), wakes.c_str());
                take(*best);
                return;
            }
            // ...and units no spot sees at all are woken instead, once each: the party walks to the point of the section's
            // path nearest the tank from which the first of them along the route sees the tank inside its aggro radius, and
            // fights what comes. The Stockade's east cells are behind bars from every spot in pull range; the old choice
            // always woke them at the section's first pull.
            if (fewest)
                for (size_t i : Targets(mobs, route, loose))
                {
                    auto const found = handles.find(mobs[i].id);
                    if (found == handles.end() || !session.nudged.insert(mobs[i].id).second)
                        continue;
                    std::optional<Point> at;
                    for (Point const& q : route)
                        if (Reach(q, mobs[i]) < mobs[i].aggro && std::fabs(q.z - mobs[i].pos.z) <= loose.otherFloor &&
                            (!at || Distance(At(tank), q) < Distance(At(tank), *at)) && SeesPlayerAt(*found->second, q, tank.GetCollisionHeight()))
                            at = q;
                    if (!at)
                        continue;
                    TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: %s must be cleared, and no spot sees %s/%u: the party walks to %s, where it sees them",
                        session.leader.ToString().c_str(), segment.name.c_str(), found->second->GetName().c_str(), found->second->GetSpawnId(),
                        Text(*at).c_str());
                    session.join = *at;
                    Enter(session, State::Travel);
                    return;
                }
            Pause(session, "No pull spot reaches the units " + segment.name + " must clear.");
            return;
        }
        std::vector<std::string> names;
        size_t deferredNow = 0;
        for (uint64 id : unplannable)
            if (session.noSpotRounds[id] >= 10 && handles.count(id))
            {
                if (far(id))
                {
                    session.deferred[id] = At(*handles[id]);
                    ++deferredNow;
                    continue;
                }
                session.skipped.insert(id);
                names.push_back(handles[id]->GetName());
            }
        session.noPlanSince.reset();
        if (names.empty())
        {
            // A fight during the 30 seconds keeps the clock running but plans nothing, so units can come out of the wait
            // short of their 10 rounds: they are judged after another wait, not paused on. Shadowfang Keep (staging,
            // sfk23-r3): an unplanned fight took 25 of the 30 seconds on the long climb, and the run paused here.
            bool const shortWait = std::any_of(unplannable.begin(), unplannable.end(),
                [&](uint64 id) { return handles.count(id) && session.noSpotRounds[id] < 10; });
            if (!deferredNow && !shortWait)
                Pause(session, "No safe pull spot was found.");
            else if (shortWait)
                TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: no clean pull yet after a short wait; waiting again",
                    session.leader.ToString().c_str());
            return;
        }
        std::string list;
        for (std::string const& name : names)
            list += (list.empty() ? "" : ", ") + name;
        session.skippedNames.insert(session.skippedNames.end(), names.begin(), names.end());
        Tell(session, "leaving alone (no clean pull from the route): " + list + ".");
    }

    // Debug: why the first few targets along the route offer no clean pull.
    template <typename Spots, typename Sight>
    void LogNoPlan(Session& session, std::vector<Mob> const& mobs, std::vector<Point> const& route, Rules const& rules,
        std::map<uint64, Creature*>& handles, Spots const& candidates, Sight const& lineOfSight)
    {
        size_t shown = 0;
        for (size_t i : Targets(mobs, route, rules))
        {
            if (shown++ >= 20)
                break;
            std::vector<size_t> const pack = PackOf(mobs, i, rules);
            std::ostringstream out;
            out << handles[mobs[i].id]->GetName() << " (" << handles[mobs[i].id]->GetSpawnId() << ") pack " << pack.size();
            if (mobs[i].depth > 0.0f)
                out << ", " << int(mobs[i].depth + 0.5f) << " yd under water";
            out << ":";
            std::string dropped;
            std::vector<Candidate> const spots = candidates(mobs[i], &dropped);
            if (spots.empty())
                out << " no walkable spot in sight";
            if (!dropped.empty())
                out << " (dropped:" << dropped << ")";
            for (Candidate const& candidate : spots)
            {
                std::string problem = IsolationProblem(candidate, mobs, i, pack, rules);
                if (problem.empty() && !lineOfSight(candidate.spot, mobs[i]))
                    problem = "no line of sight";
                if (problem.find("unit ") != std::string::npos)
                {
                    size_t const at = problem.find("unit ") + 5;
                    size_t const j = std::stoul(problem.substr(at));
                    problem.replace(at, problem.find(' ', at) - at, handles[mobs[j].id]->GetName() + "/" +
                        std::to_string(handles[mobs[j].id]->GetSpawnId()));
                }
                out << " [" << Text(candidate.spot) << " " << (problem.empty() ? std::string("ok") : problem) << "]";
            }
            TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: no %s pull: %s", session.leader.ToString().c_str(),
                rules.loose ? "loose" : "clean", out.str().c_str());
        }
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
        if (!session.bodyPull && !session.firstCast && tank.GetDistance(target) > Rules().maxThrow + 1.5f)
        {
            // A patrol walked out of reach while the tank took the spot. Patrols come back: wait up to 30 seconds,
            // then plan again (not a failed pull).
            session.waiting = "waiting for " + target->GetName() + " to come back within reach";
            if (!session.outOfReachSince)
                session.outOfReachSince = now;
            else if (now - *session.outOfReachSince > 30s)
            {
                TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %s stayed out of reach; planning again",
                    session.leader.ToString().c_str(), target->GetName().c_str());
                Enter(session, State::Plan);
            }
            return;
        }
        if (!session.firstCast)
        {
            // A patrol may have walked back to its friends since the plan (the Stockade's Riverpaw Poacher, staging
            // Dec 13: planned alone, it brought three elites): units within the assistance radius of the target now
            // that the plan did not count send the run back to planning. Centre to centre, as the planner measures packs:
            // edge to edge (GetDistance2d), two Tunneling Ghouls 10-12 yards apart in Utgarde Keep were one pack here and
            // two for the planner, and the run planned the same pull again for minutes (staging Dec 13). At most three
            // times per unit, for units that wander in and out of that radius.
            if (session.plan && session.neighbourReplans[target->GetGUID().GetRawValue()] < 3)
                for (auto const& [spawn, creature] : tank.GetMap()->GetCreatureBySpawnIdStore())
                    if (creature && creature != target && creature->IsInWorld() && creature->IsAlive() && !creature->IsInCombat() &&
                        !Harmless(creature) && creature->IsHostileTo(&tank) && !creature->HasReactState(REACT_PASSIVE) &&
                        !creature->HasUnitState(UNIT_STATE_STUNNED) && tank.InSamePhase(creature) &&
                        Distance2d(At(*creature), At(*target)) <= Rules().packRadius &&
                        std::fabs(creature->GetPositionZ() - target->GetPositionZ()) <= Rules().packHeight &&
                        tank.IsValidAttackTarget(creature, nullptr, nullptr, true) &&
                        std::find(session.plan->pack.begin(), session.plan->pack.end(), creature->GetGUID().GetRawValue()) ==
                            session.plan->pack.end())
                    {
                        TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: %s (%u) is now next to %s; planning again",
                            session.leader.ToString().c_str(), creature->GetName().c_str(), creature->GetSpawnId(),
                            target->GetName().c_str());
                        ++session.neighbourReplans[target->GetGUID().GetRawValue()];
                        Enter(session, State::Plan);
                        return;
                    }
            session.firstCast = now;
            MarkHolds(session, tank);
        }
        if (now - *session.firstCast > (session.bodyPull ? 15s : 8s))
        {
            uint64 const id = target->GetGUID().GetRawValue();
            session.rejected.insert({id, session.pullKey});
            // A boss is never left alone: its section would only plan the same pull again (the Deadmines, staging
            // Dec 13: Foe Reaper 5000 stays off line until his four Defias Watchers die, and every Taunt went nowhere).
            if (session.Current().kind == SegmentKind::Boss && target->GetEntry() == session.Current().boss)
            {
                Pause(session, "The pull on " + target->GetName() + " does not bring it (is it waiting for an event?).");
                return;
            }
            // Openers that never land on one unit (the server's line of sight disagrees with the planner's, or the
            // unit keeps to a scripted action instead of coming) leave that unit alone after two spots. The tank is
            // not stuck, so this never pauses the run; the unit may still join a fight later.
            if (++session.landFailures[id] >= 2)
            {
                session.skipped.insert(id);
                session.skippedNames.push_back(target->GetName());
                Tell(session, "leaving alone (the pull did not land twice): " + target->GetName() + ".");
                Enter(session, State::Plan);
                return;
            }
            Tell(session, "the pull on " + target->GetName() + " did not land; trying another spot.");
            Enter(session, State::Plan);
            return;
        }
        if (session.bodyPull)
        {
            // No ranged opener: walk the cleared line on to the target and hit it.
            Member* tankMember = session.Tank();
            if (!tankMember)
                return;
            if (tank.IsWithinMeleeRange(target))
            {
                if (tank.GetVictim() != target)
                {
                    tank.Attack(target, true);
                    TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: %s body pulls %s", session.leader.ToString().c_str(),
                        tank.GetName().c_str(), target->GetName().c_str());
                }
                return;
            }
            MoveTo(tank, *tankMember, At(*target), 2.0f);
            return;
        }
        if (now < session.nextCast)
            return;
        session.nextCast = now + 1500ms;
        PlayerbotAI* ai = GET_PLAYERBOT_AI(&tank);
        if (!ai)
            return;
        if (tank.IsNonMeleeSpellCasted(false))
        {
            TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %s is casting, the pull waits", session.leader.ToString().c_str(),
                tank.GetName().c_str());
            return;
        }
        std::ostringstream tried;
        for (Opener const& opener : KnownOpeners(tank))
        {
            bool const ready = tank.GetSpellHistory()->IsReady(opener.spell);
            if (ready && ai->CastSpell(opener.spell, target))
            {
                TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: %s cast %s (%u) on %s at %.1f yards",
                    session.leader.ToString().c_str(), tank.GetName().c_str(), opener.name, opener.spell,
                    target->GetName().c_str(), tank.GetDistance(target));
                return;
            }
            tried << " " << opener.name << (ready ? " refused" : " not ready");
        }
        TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: no pull on %s at %.1f yards (%s sight):%s", session.leader.ToString().c_str(),
            target->GetName().c_str(), tank.GetDistance(target), tank.IsWithinLOSInMap(target) ? "in" : "no", tried.str().c_str());
    }

    // Debug: each unit as it joins the fight (in combat with a member), where it stands and where it came from.
    void LogJoiners(Session& session, Player& tank)
    {
        for (Member const& member : session.members)
            if (Player* player = ObjectAccessor::FindConnectedPlayer(member.guid))
                for (auto const& [guid, ref] : player->GetCombatManager().GetPvECombatRefs())
                {
                    Creature* unit = ref->GetOther(player) ? ref->GetOther(player)->ToCreature() : nullptr;
                    if (!unit || !session.joined.insert(unit->GetGUID()).second)
                        continue;
                    Position const& home = unit->GetHomePosition();
                    TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %s/%u joins (with %s) at %s, %.0f yards from %s; home (%.1f, %.1f, %.1f)%s",
                        session.leader.ToString().c_str(), unit->GetName().c_str(), unit->GetSpawnId(), member.name.c_str(),
                        Text(At(*unit)).c_str(), tank.GetDistance(unit), tank.GetName().c_str(), home.GetPositionX(), home.GetPositionY(),
                        home.GetPositionZ(), session.plan && std::find(session.plan->pack.begin(), session.plan->pack.end(),
                            unit->GetGUID().GetRawValue()) != session.plan->pack.end() ? " (planned)" : "");
                }
    }

    void DoFight(Session& session, Player& tank, bool combat, Clock::time_point now)
    {
        if (combat || now - session.lastCombat < 2s)
        {
            session.waiting = session.plannedFight ? "planned pull" : "unplanned fight";
            LogJoiners(session, tank);
            SeekHidden(session, tank, now);
            Support(session, tank, now);
            HoldUnplanned(session, tank, now);
            HoldOrders(session, tank, now);
            Unhold(session, tank, now);
            Rescue(session, tank, now);
            Unstick(session, now);
            if (now >= session.nextSnapshot)
            {
                // Every second in boss fights, where a single spell can decide the fight.
                session.nextSnapshot = now + (session.Current().kind == SegmentKind::Boss ? 1s : 3s);
                std::string holds;
                for (Mark const& mark : session.marks)
                    if (Creature* unit = ObjectAccessor::GetCreature(tank, mark.target))
                        holds += " " + mark.name + "/" + std::to_string(unit->GetSpawnId()) + (unit->IsPolymorphed() ? " held" : " free") +
                            (unit->IsInCombat() ? "" : " idle");
                if (Creature* unit = session.released ? ObjectAccessor::GetCreature(tank, session.released) : nullptr)
                    holds += " next " + unit->GetName() + (unit->IsPolymorphed() ? " held" : " free");
                if (!holds.empty() && !session.holdBlocker.empty())
                    holds += " (waiting: " + session.holdBlocker + ")";
                TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: fight %s%s%s%s%s", session.leader.ToString().c_str(), Snapshot(session, tank).c_str(),
                    holds.empty() ? "" : "| holds:", holds.c_str(), session.tankKeepsOff.empty() ? "" : " | tank holds: ",
                    session.tankKeepsOff.c_str());
            }
            return;
        }
        // Every member's move starts afresh after a fight, the tank's too: its last destination (the pull spot) is
        // often the camp it walks back to, and a fight longer than 30 seconds then read as no progress, so the tank
        // stayed where the fight ended and planned the next pull from inside the room (the Stockade, staging Dec 13).
        // A chase Rescue started outlives the fight while the tank holds its ground (nothing else replaces it), and then
        // replaced every move to the next pull spot (stocks19: three spots "could not be reached").
        for (Member& member : session.members)
        {
            member.destination.reset();
            if (Player* player = member.bot ? Bot(&member) : nullptr)
                if (player->IsAlive() && player->GetMotionMaster()->GetCurrentMovementGeneratorType() == CHASE_MOTION_TYPE)
                    player->GetMotionMaster()->Clear();
        }
        ClearMarks(session);
        session.holds.clear();
        Enter(session, State::Recover);
    }

    // In combat while nobody fights: no member has a target, attackers or a spell going. Seen in the Deadmines (staging,
    // Dec 13): tank and healer stayed in combat for minutes at full health, so the run never left the fight. After
    // 20 seconds the units still in combat with the party are logged; after 45, combat with those that attack nobody
    // in the party is ended (a stuck creature keeps its combat even when it can never reach anyone). An attacker that
    // can neither hit its victim in melee nor see it attacks nobody either: Blackfathom Deeps' moonshrine ruins (staging,
    // Dec 15): a Barbed Crustacean in the water stopped 5 yards below the tank, out of its sight, and kept the party in
    // combat for 17 minutes (its path up was incomplete, so the server never made it give up).
    void Unstick(Session& session, Clock::time_point now)
    {
        std::vector<Player*> members;
        auto const outOfReach = [](Unit const* attacker, Unit const* victim)
        {
            return !attacker->IsWithinMeleeRange(victim) && !attacker->IsWithinLOSInMap(victim);
        };
        // Attackers the party cannot fight back (the Deadmines' ship cannons, not selectable) do not count as a fight.
        auto const fought = [&outOfReach](Player* player)
        {
            for (Unit* attacker : player->getAttackers())
                if (player->IsValidAttackTarget(attacker) && !outOfReach(attacker, player))
                    return true;
            return false;
        };
        for (Member const& member : session.members)
            if (Player* player = ObjectAccessor::FindConnectedPlayer(member.guid))
            {
                if (player->IsAlive() && (player->GetVictim() || fought(player) || player->IsNonMeleeSpellCasted(false)))
                {
                    // Debug: a fight whose tank has nothing to hit, and what keeps it going (stocks18: tank and healer
                    // stayed in combat for minutes with no target and no damage, and this check never started).
                    Player* tank = Bot(session.Tank());
                    if (tank && tank->IsAlive() && !tank->GetVictim() && now >= session.nextFightNote)
                    {
                        session.nextFightNote = now + 30s;
                        std::string attackers;
                        for (Unit* attacker : player->getAttackers())
                            attackers += " " + attacker->GetName() + (player->IsValidAttackTarget(attacker) ? "" : " (not attackable)");
                        std::string refs;
                        for (auto const& [guid, ref] : tank->GetCombatManager().GetPvECombatRefs())
                            if (Unit* other = ref->GetOther(tank))
                                refs += " " + other->GetName() + "/" + std::to_string(other->GetEntry()) + " " +
                                    std::to_string(int(tank->GetDistance(other))) + " yd" + (tank->IsWithinLOSInMap(other) ? "" : " no sight") +
                                    " ->" + (other->GetVictim() ? other->GetVictim()->GetName() : std::string("none"));
                        TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %s keeps the fight going (victim %s, casting %d, attackers:%s); %s in combat with:%s",
                            session.leader.ToString().c_str(), player->GetName().c_str(),
                            player->GetVictim() ? player->GetVictim()->GetName().c_str() : "none", player->IsNonMeleeSpellCasted(false),
                            attackers.empty() ? " none" : attackers.c_str(), tank->GetName().c_str(), refs.empty() ? " nothing" : refs.c_str());
                    }
                    session.idleCombatSince.reset();
                    session.idleLogged = false;
                    return;
                }
                members.push_back(player);
            }
        if (!session.idleCombatSince)
            session.idleCombatSince = now;
        auto const idle = now - *session.idleCombatSince;
        if (idle < 20s)
            return;
        auto const partyMember = [&members](Unit const* unit)
        {
            return unit && std::find(members.begin(), members.end(), unit) != members.end();
        };
        std::vector<CombatReference*> stale;
        std::string seen;
        // Units held by crowd control fight nobody, but they are no stuck combat: Unhold brings them to the tank.
        auto const held = [&session](Unit const* unit)
        {
            return unit->GetGUID() == session.released ||
                std::any_of(session.marks.begin(), session.marks.end(), [unit](Mark const& mark) { return mark.target == unit->GetGUID(); });
        };
        for (Player* player : members)
            for (auto const& [guid, ref] : player->GetCombatManager().GetPvECombatRefs())
            {
                Unit* other = ref->GetOther(player);
                if (!other || partyMember(other))
                    continue;
                Unit* victim = other->GetVictim();
                seen += (seen.empty() ? "" : "; ") + player->GetName() + " with " + other->GetName() + " (" +
                    std::to_string(other->GetEntry()) + ", " + std::to_string(int(player->GetDistance(other))) + " yd, " +
                    (other->IsAlive() ? "alive" : "dead") + (other->ToCreature() && other->ToCreature()->IsInEvadeMode() ? ", evading" : "") +
                    ", target " + (victim ? victim->GetName() : std::string("none")) + ")";
                if ((!partyMember(victim) || !player->IsValidAttackTarget(other) || outOfReach(other, victim)) && !held(other) &&
                    std::find(stale.begin(), stale.end(), ref) == stale.end())
                    stale.push_back(ref);
            }
        if (!session.idleLogged)
        {
            session.idleLogged = true;
            TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: in combat but nobody fights for 20 seconds: %s", session.leader.ToString().c_str(),
                seen.empty() ? "no combat references" : seen.c_str());
        }
        if (idle < 45s || stale.empty())
            return;
        TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: ending %u stale combat references after 45 seconds", session.leader.ToString().c_str(),
            uint32(stale.size()));
        for (CombatReference* ref : stale)
            ref->EndCombat();
        session.idleCombatSince.reset();
        session.idleLogged = false;
    }

    // Bots in the party (not the tank or healer) whose class has crowd control they know and whose "cc" strategy is on,
    // one per raid icon. Their index is the bit in Mob::ccBy.
    std::vector<Caster> Casters(Session& session)
    {
        std::vector<Caster> casters;
        if (!CrowdControlEnabled)
            return casters;
        for (Member const& member : session.members)
        {
            Player* player = member.bot && !member.tank && !member.healer ? Bot(&member) : nullptr;
            PlayerbotAI* ai = player && player->IsAlive() ? GET_PLAYERBOT_AI(player) : nullptr;
            if (!ai || !ai->HasStrategy("cc", BOT_STATE_COMBAT) || casters.size() >= std::size(HoldIcons))
                continue;
            for (CrowdControlSpell const& spell : CrowdControls(player->GetClass()))
                if (player->HasSpell(spell.spell))
                {
                    casters.push_back({member.guid, spell});
                    break;
                }
        }
        return casters;
    }

    // At the pull, the tank marks the units of the pack crowd control will hold, one raid icon per caster, and each
    // caster's "rti cc" is set to its icon. In a dungeon the bots' "cc" strategies hold only the unit with their icon
    // (HasCcTargetTrigger), cast once it is in the fight, and cast again when it breaks free while still marked; the
    // other bots leave marked units alone (FindNonCcTargetStrategy) and do not attack held ones (RespectCrowdControl).
    void MarkHolds(Session& session, Player& tank)
    {
        ClearMarks(session);
        Group* group = tank.GetGroup();
        if (!group || session.holds.empty())
            return;
        std::string told;
        for (auto const& [guid, c] : session.holds)
        {
            Creature* unit = ObjectAccessor::GetCreature(tank, guid);
            Member* member = c < session.casters.size() ? session.Find(session.casters[c].guid) : nullptr;
            Player* caster = Bot(member);
            PlayerbotAI* ai = caster && caster->IsAlive() ? GET_PLAYERBOT_AI(caster) : nullptr;
            if (!unit || !unit->IsAlive() || !ai || c >= std::size(HoldIcons))
                continue;
            auto const& [icon, iconName] = HoldIcons[c];
            Value<std::string>* rti = ai->GetAiObjectContext()->GetValue<std::string>("rti cc");
            if (!member->rtiCc)
                member->rtiCc = rti->Get();
            rti->Set(iconName);
            group->SetTargetIcon(icon, tank.GetGUID(), guid, 0);
            session.marks.push_back({icon, guid, caster->GetGUID(), unit->GetName()});
            told += (told.empty() ? "" : ", ") + unit->GetName() + " (" + iconName + ", " + member->name + "'s " +
                session.casters[c].spell.name + ")";
        }
        if (!told.empty())
            Tell(session, tank.GetName() + " marks for crowd control: " + told + ".");
    }

    void ClearMark(Session& session, Mark const& mark)
    {
        Player* leader = ObjectAccessor::FindPlayer(session.leader);
        if (Group* group = leader ? leader->GetGroup() : nullptr)
            if (group->GetTargetIcon(mark.icon) == mark.target)
                group->SetTargetIcon(mark.icon, ObjectGuid::Empty, ObjectGuid::Empty, 0);
    }

    void ClearMarks(Session& session)
    {
        for (Mark const& mark : session.marks)
            ClearMark(session, mark);
        session.marks.clear();
        session.released.Clear();
    }

    // An unplanned fight gets crowd control too, by the planner's rules (CrowdControlFor): with two or more elites in
    // the fight, each caster holds one elite its spell works on, never the tank's target and never them all. Elites not
    // on the tank go first, the farthest first. Chosen within the fight's first 6 seconds (a pack's friends join a
    // moment after the first unit); elites that join later, up to 15 seconds in, get the casters still free, and the
    // units already held keep theirs. Staging, the Deadmines (Dec 14): no spot outside the Ironclad Cove's door sees
    // the four Defias elites behind it, so they only ever came as an unplanned fight; on the dock, an unplanned Defias
    // Pirate pack killed a mage. On the Ironclad Cove's dock, a Defias Squallshaper's Pirates leapt in one by one after
    // the first choice (Leaping Cleave), and with one of two mages holding one of them, three elites killed the tank.
    // A civilian hit into the fight (an area spell on the goblin foundry's Mine Bunny) is held first, even when the tank
    // fights it, and is no elite of the fight: the tank went for the Bunny, the Goblin Overseer was marked as the second
    // elite, and while its Polymorph had not landed it killed a mage (staging, Dec 14). A marked unit is no target for
    // the tank (FindNonCcTargetStrategy), so it turns to the rest (see Rescue).
    // A planned fight keeps its planned crowd control, and units that were not in the planned pack but join within its
    // first 15 seconds get the casters still free by the same rules. Staging, the Deadmines (Dec 15): in three runs out
    // of three, a planned pull of a Defias Squallshaper and one Pirate on the Ironclad Cove's dock brought one to four
    // more Defias elites while a mage stood free; one run lost the tank there.
    void HoldUnplanned(Session& session, Player& tank, Clock::time_point now)
    {
        bool const planned = session.plannedFight && session.plan;
        if (session.released || (session.plannedFight && !planned) ||
            (!planned && !session.unplannedHolds && !session.marks.empty()) ||
            now - session.since > (planned || session.unplannedHolds ? 15s : 6s))
            return;
        auto const inPlan = [&session, planned](Creature const* unit)
        {
            return planned && std::find(session.plan->pack.begin(), session.plan->pack.end(), unit->GetGUID().GetRawValue()) !=
                session.plan->pack.end();
        };
        std::vector<Creature*> fighting;
        auto const add = [&](Unit* unit)
        {
            Creature* creature = unit ? unit->ToCreature() : nullptr;
            if (creature && creature->IsAlive() && creature->IsInCombat() && !creature->IsPolymorphed() &&
                tank.IsValidAttackTarget(creature) && std::find(fighting.begin(), fighting.end(), creature) == fighting.end())
                fighting.push_back(creature);
        };
        for (Member const& member : session.members)
            if (Player* player = ObjectAccessor::FindConnectedPlayer(member.guid); player && player->IsAlive())
                for (Unit* attacker : player->getAttackers())
                    add(attacker);
        for (auto const& [guid, ref] : tank.GetCombatManager().GetPvECombatRefs())
            add(ref->GetOther(&tank));
        size_t const elites = std::count_if(fighting.begin(), fighting.end(),
            [](Creature const* unit) { return unit->isElite() && !unit->IsCivilian(); });
        size_t const civilians = std::count_if(fighting.begin(), fighting.end(), [](Creature const* unit) { return unit->IsCivilian(); });
        if (elites < 2 && !civilians)
            return;  // more may come; asked again next tick
        // Units already held (polymorphed) fight no more, but still count: the fight is no smaller for it.
        size_t const resting = std::count_if(session.holds.begin(), session.holds.end(), [&](std::pair<ObjectGuid, size_t> const& hold)
        {
            Creature const* unit = ObjectAccessor::GetCreature(tank, hold.first);
            return unit && unit->IsAlive() && std::find(fighting.begin(), fighting.end(), unit) == fighting.end();
        });
        if (session.unplannedHolds && elites + civilians + resting <= session.unplannedCount)
            return;  // nobody new joined since the last choice
        bool const more = session.unplannedHolds;
        session.unplannedHolds = true;
        session.unplannedCount = elites + civilians + resting;
        if (!more && !planned)
        {
            session.casters = Casters(session);
            session.holds.clear();
        }
        auto const holding = [&session](Creature const* unit)
        {
            return std::any_of(session.holds.begin(), session.holds.end(),
                [unit](std::pair<ObjectGuid, size_t> const& hold) { return hold.first == unit->GetGUID(); });
        };
        Unit const* const target = tank.GetVictim();
        std::vector<Creature*> order;
        for (Creature* unit : fighting)
            if (!holding(unit) && !inPlan(unit) &&
                (unit->IsCivilian() || (elites >= 2 && unit != target && unit->isElite() && !unit->IsDungeonBoss() && !unit->isWorldBoss())))
                order.push_back(unit);
        std::stable_sort(order.begin(), order.end(), [&tank](Creature const* a, Creature const* b)
        {
            if (a->IsCivilian() != b->IsCivilian())
                return a->IsCivilian();
            bool const aTank = a->GetVictim() == &tank;
            bool const bTank = b->GetVictim() == &tank;
            if (aTank != bTank)
                return !aTank;
            return tank.GetDistance(a) > tank.GetDistance(b);
        });
        size_t held = 0;  // elites held (civilians do not count)
        size_t asleep = 0;  // of those, the ones already held (not counted among `elites`, which are still fighting)
        uint32 used = 0;
        // Holds chosen before stay with their casters while their units live; later joiners get the casters left.
        session.holds.erase(std::remove_if(session.holds.begin(), session.holds.end(), [&tank](std::pair<ObjectGuid, size_t> const& hold)
        {
            Creature const* unit = ObjectAccessor::GetCreature(tank, hold.first);
            return !unit || !unit->IsAlive();
        }), session.holds.end());
        size_t const before = session.holds.size();
        for (auto const& [guid, c] : session.holds)
        {
            Creature const* unit = ObjectAccessor::GetCreature(tank, guid);
            used |= c < 32 ? 1u << c : 0u;
            held += unit && !unit->IsCivilian() ? 1 : 0;
            asleep += unit && !unit->IsCivilian() && std::find(fighting.begin(), fighting.end(), unit) == fighting.end() ? 1 : 0;
        }
        size_t const most = elites + asleep ? elites + asleep - 1 : 0;  // one elite is always fought
        for (Creature* unit : order)
        {
            if (!unit->IsCivilian() && held >= most)
                break;
            for (size_t c = 0; c < session.casters.size() && c < 32; ++c)
            {
                SpellInfo const* info = sSpellMgr->GetSpellInfo(session.casters[c].spell.spell);
                if ((used & (1u << c)) || !(session.casters[c].spell.types & unit->GetCreatureTypeMask()) || !info ||
                    unit->IsImmunedToSpell(info, ~0u))
                    continue;
                used |= 1u << c;
                session.holds.emplace_back(unit->GetGUID(), c);
                held += unit->IsCivilian() ? 0 : 1;
                break;
            }
        }
        if (session.holds.size() == before)
            return;
        TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: %s fight with %u elites and %u civilians; crowd control for %u%s",
            session.leader.ToString().c_str(), planned ? "planned" : "unplanned", uint32(elites), uint32(civilians),
            uint32(session.holds.size()), planned ? " (joined)" : more ? " (more joined)" : "");
        MarkHolds(session, tank);
    }

    // The casters' own "cc" strategies cast only once their unit counts among their attackers, after their current
    // cast, and from where they stand; the pack meanwhile reaches the tank. Staging (the Stockade, Dec 13): the tank
    // died before the first Polymorph landed. So each caster is ordered: in reach and sight of its marked unit (in the
    // fight and not yet held), it drops what it casts and casts its crowd control; out of reach, it closes in.
    void HoldOrders(Session& session, Player& tank, Clock::time_point now)
    {
        for (Mark const& mark : session.marks)
        {
            Creature* unit = ObjectAccessor::GetCreature(tank, mark.target);
            Member* member = nullptr;
            for (Member& candidate : session.members)
                if (candidate.guid == mark.caster)
                    member = &candidate;
            Player* caster = Bot(member);
            PlayerbotAI* ai = caster && caster->IsAlive() ? GET_PLAYERBOT_AI(caster) : nullptr;
            if (!unit || !unit->IsAlive() || !unit->IsInCombat() || unit->IsPolymorphed() || !ai || now < member->nextHold)
                continue;
            Caster const* spell = nullptr;
            for (Caster const& known : session.casters)
                if (known.guid == mark.caster)
                    spell = &known;
            if (!spell)
                continue;
            if (Spell const* current = caster->GetCurrentSpell(CURRENT_GENERIC_SPELL); current && current->GetSpellInfo()->Id == spell->spell.spell)
                continue;
            member->nextHold = now + 1s;
            if (caster->HasUnitState(UNIT_STATE_ROOT | UNIT_STATE_STUNNED | UNIT_STATE_CONFUSED))
                continue;
            float const distance = caster->GetDistance(unit);
            if (distance <= 27.0f && caster->IsWithinLOSInMap(unit))
            {
                if (caster->IsNonMeleeSpellCasted(false))
                    caster->InterruptNonMeleeSpells(false);
                if (!caster->movespline->Finalized())
                    caster->StopMoving();
                bool const cast = ai->CastSpell(spell->spell.spell, unit);
                TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %s casts %s on %s at %.1f yards: %s", session.leader.ToString().c_str(),
                    caster->GetName().c_str(), spell->spell.name, unit->GetName().c_str(), distance, cast ? "started" : "refused");
                continue;
            }
            // Out of reach or sight: a unit on its way comes into sight by itself (stocks16: mages walked into the cell rooms
            // and cast from 0 yards). Otherwise walk on only until the unit is in reach and sight, never more than 25 yards,
            // and never past units that are not in the fight.
            if (HoldsGround(session) && (unit->isMoving() || Wakes(*caster, *unit)))
                continue;
            std::optional<std::vector<Point>> path = Walk(*caster, At(*caster), At(*unit), 80.0f);
            std::optional<std::vector<Point>> seen = path ? UntilSight(*caster, *path, *unit, 24.0f) : std::nullopt;
            if (!seen || Length(*seen) > 25.0f)
                continue;
            // On every route, not past idle units (see Support).
            if (Creature* idle = WalkWakes(*caster, *seen))
            {
                TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %s does not close in on %s: the walk passes %s/%u",
                    session.leader.ToString().c_str(), caster->GetName().c_str(), unit->GetName().c_str(), idle->GetName().c_str(),
                    idle->GetSpawnId());
                continue;
            }
            Launch(*caster, *member, *seen);
            TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %s closes in on %s to hold it (%.1f yards%s)", session.leader.ToString().c_str(),
                caster->GetName().c_str(), unit->GetName().c_str(), distance, caster->IsWithinLOSInMap(unit) ? "" : ", no line of sight");
        }
    }

    // Once nothing else of the fight is left, held units are fought one at a time: the nearest comes off its mark (so
    // nobody holds it again) and the tank breaks the hold with an opener that hits, or the hold runs out on its own.
    void Unhold(Session& session, Player& tank, Clock::time_point now)
    {
        if (session.marks.empty() && !session.released)
            return;
        // Marks on units that died, and marks whose caster died (nobody holds those any more), go.
        for (auto it = session.marks.begin(); it != session.marks.end();)
        {
            Creature* unit = ObjectAccessor::GetCreature(tank, it->target);
            Player* caster = ObjectAccessor::FindConnectedPlayer(it->caster);
            if (!unit || !unit->IsAlive() || !caster || !caster->IsAlive())
            {
                ClearMark(session, *it);
                it = session.marks.erase(it);
            }
            else
                ++it;
        }
        auto const marked = [&session](Unit const* unit)
        {
            return std::any_of(session.marks.begin(), session.marks.end(), [unit](Mark const& mark) { return mark.target == unit->GetGUID(); });
        };
        Creature* released = session.released ? ObjectAccessor::GetCreature(tank, session.released) : nullptr;
        if (released && (!released->IsAlive() || !released->IsInCombat()))
        {
            session.released.Clear();
            released = nullptr;
        }
        // Anyone in the party fighting, or being hit by, a unit that is not held: the fight goes on.
        session.holdBlocker.clear();
        for (Member const& member : session.members)
            if (Player* player = ObjectAccessor::FindConnectedPlayer(member.guid); player && player->IsAlive())
            {
                Unit* victim = player->GetVictim();
                if (victim && victim->IsAlive() && !marked(victim) && !victim->IsPolymorphed())
                {
                    session.holdBlocker = member.name + " fights " + victim->GetName();
                    return;
                }
                for (Unit* attacker : player->getAttackers())
                    if (attacker->IsAlive() && !marked(attacker) && !attacker->IsPolymorphed())
                    {
                        session.holdBlocker = attacker->GetName() + "/" + std::to_string(attacker->ToCreature() ?
                            attacker->ToCreature()->GetSpawnId() : 0) + " on " + member.name + (player->IsValidAttackTarget(attacker) ? "" : " (not attackable)") +
                            (attacker->ToCreature() && attacker->ToCreature()->IsInEvadeMode() ? " (evading)" : "") + " at " +
                            std::to_string(int(player->GetDistance(attacker))) + " yd";
                        return;
                    }
            }
        if (!released)
        {
            // The nearest held unit, one that broke free first.
            Mark const* next = nullptr;
            Creature* nextUnit = nullptr;
            for (Mark const& mark : session.marks)
                if (Creature* unit = ObjectAccessor::GetCreature(tank, mark.target); unit && unit->IsInCombat())
                    if (!nextUnit || (nextUnit->IsPolymorphed() && !unit->IsPolymorphed()) ||
                        (nextUnit->IsPolymorphed() == unit->IsPolymorphed() && tank.GetDistance(unit) < tank.GetDistance(nextUnit)))
                    {
                        next = &mark;
                        nextUnit = unit;
                    }
            if (!next)
                return;
            Tell(session, tank.GetName() + " takes " + next->name + " next.");
            session.released = next->target;
            ClearMark(session, *next);
            session.marks.erase(session.marks.begin() + (next - session.marks.data()));
            released = nextUnit;
        }
        // Still held: break it with an opener that hits, when one is ready and in reach. Otherwise the hold runs out.
        if (!released->IsPolymorphed() || !tank.IsAlive() || now < session.nextCast || tank.IsNonMeleeSpellCasted(false))
            return;
        PlayerbotAI* ai = GET_PLAYERBOT_AI(&tank);
        if (!ai)
            return;
        session.nextCast = now + 1500ms;
        for (Opener const& opener : KnownOpeners(tank))
            if (opener.damages && tank.GetSpellHistory()->IsReady(opener.spell) && tank.GetDistance(released) <= 30.0f &&
                tank.IsWithinLOSInMap(released) && ai->CastSpell(opener.spell, released))
            {
                TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: %s cast %s on %s to break its crowd control",
                    session.leader.ToString().c_str(), tank.GetName().c_str(), opener.name, released->GetName().c_str());
                return;
            }
        // No such opener ready (Heroic Throw has a 30-second cooldown, and Polymorph lasts close to a minute: Ragefire
        // Chasm, staging Dec 13, waited on every one): the tank walks up and hits it. Its own combat logic does not,
        // since bots drop a held target.
        Member* tankMember = session.Tank();
        if (tank.IsWithinMeleeRange(released) && tank.IsWithinLOSInMap(released))
        {
            tank.SetFacingToObject(released);
            tank.AttackerStateUpdate(released);
            TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %s hits %s to break its crowd control", session.leader.ToString().c_str(),
                tank.GetName().c_str(), released->GetName().c_str());
        }
        else if (Creature* idle = HoldsGround(session) ? Wakes(tank, *released) : nullptr)
        {
            // Not past units that are not in the fight (stocks15: walking up to a Vicious Thug held in the north cell room
            // woke the Shifty Thief pack beside it, and the party wiped). The hold runs out, and the freed unit comes.
            std::string const why = released->GetName() + " is past " + idle->GetName() + "/" + std::to_string(idle->GetSpawnId());
            if (session.holdBlocker != why)
                TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %s waits for %s to come: %s", session.leader.ToString().c_str(),
                    tank.GetName().c_str(), released->GetName().c_str(), why.c_str());
            session.holdBlocker = why;
        }
        else if (tankMember && tank.GetDistance(released) < 40.0f)
            MoveTo(tank, *tankMember, At(*released), 2.0f);
    }

    // A unit hitting someone in the party while the tank has nothing to fight (an add that went straight for the
    // healer, say) never gets the tank's attention from the bots' own combat logic: the tank opens on it.
    // The tank holds its ground while closing in on its target would wake units that are not in the fight. A warrior
    // Charges a target out of melee range (and every melee tank walks to it): after Heroic Throw it ran into the pack's
    // cell room, the party followed, and a second pack there joined; and when the pulled prisoner died at once (the
    // guards had hurt it), the tank went after the rest of its pack in the same room (the Stockade, staging Dec 13).
    // Playerbots' own combat "stay" strategy does exactly that: no reach-melee moves or gap closers while it is on (AC
    // #827). In path sections, from the first cast of a pull to the end of its fight, Dungeon Clear sets it while the
    // straight way to the tank's target passes an idle hostile unit inside its aggro radius plus the planner's margin
    // (points the tank already stands closer than are not counted), or while there is nothing to close in on, and takes
    // it off when the way to a target out of melee range is clear. The target then comes,
    // or the party's ranged kill it. Rescue and the crowd-control breaks still move the tank. Only on the routes listed
    // in LegendsBots.DungeonClear.HoldPullSpot (default the Stockade), and in route sections marked `hold` (the Deadmines'
    // Ironclad Cove: staging, Dec 15, the tank Charged a Defias Squallshaper on the dock in every run, next to more Defias
    // elites, and the party following it woke the Pirates beside the ramp): elsewhere the tank closes in as before.
    bool HoldsGround(Session const& session) const
    {
        return session.route && (HoldRoutes.Allows(session.route->map, session.route->difficulty) ||
            (session.segment < session.route->segments.size() && session.route->segments[session.segment].hold));
    }

    static Creature* Wakes(Player& tank, Unit const& to)
    {
        Point const from = At(tank);
        Point const at = At(to);
        float const length = Distance(from, at);
        for (auto const& [spawn, creature] : tank.GetMap()->GetCreatureBySpawnIdStore())
        {
            if (!creature || creature == &to || !creature->IsInWorld() || !creature->IsAlive() || creature->IsInCombat() ||
                Harmless(creature) || creature->HasReactState(REACT_PASSIVE) || creature->HasUnitState(UNIT_STATE_STUNNED) || !tank.InSamePhase(creature) ||
                tank.GetDistance2d(creature) > 90.0f || !creature->IsHostileTo(&tank) || !tank.IsValidAttackTarget(creature, nullptr, nullptr, true))
                continue;
            float const reach = creature->GetAttackDistance(&tank) + creature->GetObjectSize() + tank.GetObjectSize() + Rules().aggroMargin;
            Point const unit = At(*creature);
            float const now = Distance2d(from, unit);
            for (float walked = 4.0f; walked < length + 4.0f; walked += 4.0f)
            {
                Point const p = Along({from, at}, std::min(walked, length));
                float const distance = Distance2d(p, unit);
                if (distance <= reach && distance < now - 1.0f && std::fabs(p.z - unit.z) <= 8.0f)
                    return creature;
            }
        }
        return nullptr;
    }

    // The first idle hostile unit a walk brings the bot within that unit's aggro radius plus the planner's margin of
    // (points the bot already stands closer than are not counted), as Wakes does for the straight way.
    static Creature* WalkWakes(Player& bot, std::vector<Point> const& walk)
    {
        if (walk.size() < 2)
            return nullptr;
        Point const from = At(bot);
        for (auto const& [spawn, creature] : bot.GetMap()->GetCreatureBySpawnIdStore())
        {
            if (!creature || !creature->IsInWorld() || !creature->IsAlive() || creature->IsInCombat() || Harmless(creature) ||
                creature->HasReactState(REACT_PASSIVE) || creature->HasUnitState(UNIT_STATE_STUNNED) || !bot.InSamePhase(creature) ||
                bot.GetDistance2d(creature) > 90.0f || !creature->IsHostileTo(&bot) || !bot.IsValidAttackTarget(creature, nullptr, nullptr, true))
                continue;
            float const reach = creature->GetAttackDistance(&bot) + creature->GetObjectSize() + bot.GetObjectSize() + Rules().aggroMargin;
            Point const unit = At(*creature);
            float const now = Distance2d(from, unit);
            for (Point const& p : walk)
            {
                float const distance = Distance2d(p, unit);
                if (distance <= reach && distance < now - 1.0f && std::fabs(p.z - unit.z) <= 8.0f)
                    return creature;
            }
        }
        return nullptr;
    }

    // A creature's line of sight to a player standing at `at`, as Creature::CanStartAttack checks it
    // (WorldObject::IsWithinLOSInMap: from the creature's hit sphere toward the player's eyes, to the player's feet
    // plus the creature's own collision height).
    static bool SeesPlayerAt(Creature const& creature, Point const& at, float playerHeight)
    {
        float x, y, z;
        creature.GetHitSpherePointFor({at.x, at.y, at.z + playerHeight}, x, y, z);
        return creature.GetMap()->isInLineOfSight(x, y, z, at.x, at.y, at.z + creature.GetCollisionHeight(), creature.GetPhaseMask(),
            VMAP::ModelIgnoreFlags::Nothing);
    }

    // The units (indices into `mobs`, not of `pack`) a planned walk would wake as the server decides it
    // (Creature::CanStartAttack): a point of the walk inside a unit's aggro radius (Mob::aggro) plus the tight margin
    // that the unit also sees (its line of sight to a player there, WorldObject::IsWithinLOSInMap), at the point or a
    // yard and a half to either side of it: through the Stockade's cell bars, sight comes and goes within a yard.
    // Points the walk starts closer than are not counted. Only units of known aggro radius.
    static std::vector<size_t> Woken(Player& tank, std::vector<Mob> const& mobs, std::map<uint64, Creature*> const& handles,
        std::vector<Point> const& walk, std::vector<size_t> const& pack, Rules const& rules, size_t enough = SIZE_MAX)
    {
        std::vector<size_t> out;
        if (walk.empty())
            return out;
        float const tankHeight = tank.GetCollisionHeight();
        for (size_t j = 0; j < mobs.size() && out.size() < enough; ++j)
        {
            auto const found = handles.find(mobs[j].id);
            if (found == handles.end() || mobs[j].aggro <= 0.0f || std::find(pack.begin(), pack.end(), j) != pack.end())
                continue;
            Creature const& creature = *found->second;
            auto const sees = [&](float x, float y, float z) { return SeesPlayerAt(creature, {x, y, z}, tankHeight); };
            float const limit = std::min(mobs[j].aggro + rules.tightMargin, Reach(walk.front(), mobs[j]) - 0.5f);
            for (size_t k = 0; k < walk.size(); ++k)
            {
                Point const& q = walk[k];
                float const across = Distance2d(q, mobs[j].pos);
                if ((k % 2 && k + 1 != walk.size()) || std::fabs(q.z - mobs[j].pos.z) > rules.otherFloor || Reach(q, mobs[j]) >= limit ||
                    across < 0.1f)
                    continue;  // every second point (two yards apart) and the last
                float const sideX = -(q.y - mobs[j].pos.y) / across * 1.5f, sideY = (q.x - mobs[j].pos.x) / across * 1.5f;
                if (sees(q.x, q.y, q.z) || sees(q.x + sideX, q.y + sideY, q.z) || sees(q.x - sideX, q.y - sideY, q.z))
                {
                    out.push_back(j);
                    break;
                }
            }
        }
        return out;
    }

    void TankStay(Session& session, bool on, std::string const& why)
    {
        Member* member = session.Tank();
        Player* tank = Bot(member);
        PlayerbotAI* ai = tank ? GET_PLAYERBOT_AI(tank) : nullptr;
        if (!member || !ai || member->pullStay == on)
            return;
        if (on)
        {
            if (ai->HasStrategy("stay", BOT_STATE_COMBAT))
                return;  // someone else told it to stay; that is not ours to undo
            ai->ChangeStrategy("+stay", BOT_STATE_COMBAT);
        }
        else if (ai->HasStrategy("stay", BOT_STATE_COMBAT))
            ai->ChangeStrategy("-stay", BOT_STATE_COMBAT);
        member->pullStay = on;
        session.tankKeepsOff = on ? why : "";
        TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %s %s (%s)", session.leader.ToString().c_str(), member->name.c_str(),
            on ? "holds its ground" : "may close in again", why.c_str());
    }

    void GuardTank(Session& session, Player& tank, Clock::time_point now)
    {
        bool const pulling = session.state == State::Pull ? session.firstCast.has_value() : session.state == State::Fight;
        // Holding off from a target out of reach counts toward the fight's 12 seconds only while it lasts.
        auto const unguard = [&session, now]()
        {
            if (session.guardSince)
                session.guardTotal += now - *session.guardSince;
            session.guardSince.reset();
        };
        if (!HoldsGround(session) || !pulling || session.Current().kind != SegmentKind::Path || session.bodyPull || !tank.IsAlive())
        {
            unguard();
            if (!pulling)
            {
                session.guardTotal = {};  // a new fight starts with its own 12 seconds
                session.hiddenSince.reset();
                session.seekingUntil.reset();
                session.seekRefusedSince.reset();
                session.rescueRefusedSince.reset();
            }
            return TankStay(session, false, "no pull");
        }
        if (session.seekingUntil && now < *session.seekingUntil)
        {
            unguard();
            return TankStay(session, false, "walking into sight of a unit fighting from cover");
        }
        PlayerbotAI* ai = GET_PLAYERBOT_AI(&tank);
        Unit* target = session.state == State::Pull ? ObjectAccessor::GetCreature(tank, session.pullTarget) : nullptr;
        if (!target && ai)
            target = ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Get();
        if (!target)
            target = tank.GetVictim();
        // Nothing to go to, or already there: the tank stays put (between targets its own logic would otherwise Charge the
        // next one before the next check; stocks16: it stepped 9 yards toward the next pack that way).
        if (!target || !target->IsAlive())
        {
            unguard();
            return TankStay(session, true, "no target");
        }
        if (tank.IsWithinMeleeRange(target) && tank.IsWithinLOSInMap(target))
        {
            unguard();
            return TankStay(session, true, target->GetName() + " is in melee range");
        }
        std::string const way = "the way from " + Text(At(tank)) + " to " + target->GetName() + " at " + Text(At(*target));
        Creature* idle = Wakes(tank, *target);
        if (!idle)
        {
            unguard();
            return TankStay(session, false, way + " is clear");
        }
        // At most 12 seconds in one fight, over all its targets: a unit that shoots from where it stands never comes, and
        // the party's ranged may not take it on (stocks17: a Riverpaw Poacher shot the waiting tank for minutes; Utgarde
        // Keep, uk72-hold10: two Proto-Drake Handlers took turns as the target, each restarting a per-target limit, while
        // they killed both mages). Then the tank goes anyway. Seconds in which the party wears the target down do not
        // count.
        if (!session.guardSince)
            session.guardSince = now;
        // While the party wears the target down, the wait does not count (the Stockade, st27-st1-1: a Riverpaw Poacher in
        // Hogger's room shot the tank from 35 yards and was down to 40% when the 12 seconds ran out; the tank's Charge and
        // walk toward it woke Hogger and five gnolls, and the party wiped).
        bool const wasDropping = session.guardWatch.unit == target->GetGUID() && session.guardWatch.dropping;
        if (session.guardWatch.Dropping(*target, now))
        {
            session.guardSince = now;
            if (!wasDropping)
                TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %s keeps holding: the party wears %s down (%.0f%%)",
                    session.leader.ToString().c_str(), tank.GetName().c_str(), target->GetName().c_str(), target->GetHealthPct());
        }
        if (session.guardTotal + (now - *session.guardSince) > 12s)
            return TankStay(session, false, way + " passes " + idle->GetName() + "/" + std::to_string(idle->GetSpawnId()) +
                ", but the fight has waited 12 seconds");
        TankStay(session, true, way + " passes " + idle->GetName() + "/" + std::to_string(idle->GetSpawnId()) + " at " +
            Text(At(*idle)));
    }

    // Units that fight the party from where the tank cannot see them, and stay there, end no fight: the Stockade's gnoll
    // cells (staging, north3): a Riverpaw Shaman and a Poacher stood in their cell for minutes, targeting the tank out of
    // its sight, while it held its ground. After 8 seconds the tank walks until it sees the nearest of them (at most 30
    // yards along the walk), and its own combat logic and Rescue take over from there. On routes that do not hold their
    // ground, only while the tank has no target: it closes in on its target by itself, but bots pick targets only among
    // units they see (the Deadmines' mast room, staging Dec 14: a Defias Envoker 16 yards from the tank, out of its sight
    // and targeting it, kept the fight going for five minutes while nobody fought).
    void SeekHidden(Session& session, Player& tank, Clock::time_point now)
    {
        if (!tank.IsAlive() || (!HoldsGround(session) && tank.GetVictim()))
            return;
        if (session.seekingUntil && now < *session.seekingUntil)
            return;
        Unit* hidden = nullptr;
        for (auto const& [guid, ref] : tank.GetCombatManager().GetPvECombatRefs())
        {
            Unit* other = ref->GetOther(&tank);
            Unit* victim = other ? other->GetVictim() : nullptr;
            if (!other || !other->IsAlive() || other->isMoving() || !victim || !session.Find(victim->GetGUID()) ||
                other->IsPolymorphed() || tank.GetDistance(other) > 45.0f || tank.IsWithinLOSInMap(other) ||
                std::any_of(session.marks.begin(), session.marks.end(), [other](Mark const& mark) { return mark.target == other->GetGUID(); }))
                continue;
            if (!hidden || tank.GetDistance(other) < tank.GetDistance(hidden))
                hidden = other;
        }
        if (!hidden)
        {
            session.hiddenSince.reset();
            session.seekRefusedSince.reset();
            return;
        }
        if (!session.hiddenSince)
            session.hiddenSince = now;
        if (now - *session.hiddenSince < 8s)
            return;
        session.hiddenSince.reset();
        Member* tankMember = session.Tank();
        std::optional<std::vector<Point>> path = tankMember ? Walk(tank, At(tank), At(*hidden), 90.0f) : std::nullopt;
        std::optional<std::vector<Point>> seen = path ? UntilSight(tank, *path, *hidden, 25.0f) : std::nullopt;
        if (!seen || Length(*seen) > 30.0f)
        {
            TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %s fights from out of %s's sight, and no short walk sees it",
                session.leader.ToString().c_str(), hidden->GetName().c_str(), tank.GetName().c_str());
            return;
        }
        // Not past idle units for the first 30 seconds (the unit may yet come, or the rest of the fight end): the Deadmines'
        // Ironclad Cove (staging, Dec 15, with the hold): a Defias Squallshaper on the ship's deck fought the tank on the
        // dock below, the walk into its sight went up onto the deck and two more Defias Pirates joined while the party was
        // 40 yards behind; the tank died. After that the tank goes anyway, so the fight cannot stall.
        if (Creature* idle = WalkWakes(tank, *seen))
        {
            if (!session.seekRefusedSince)
                session.seekRefusedSince = now;
            if (now - *session.seekRefusedSince < 30s)
            {
                TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %s fights from out of %s's sight; the walk into its sight passes %s/%u",
                    session.leader.ToString().c_str(), hidden->GetName().c_str(), tank.GetName().c_str(), idle->GetName().c_str(),
                    idle->GetSpawnId());
                session.hiddenSince = now - 4s;  // asked again in 4 seconds
                return;
            }
        }
        session.seekRefusedSince.reset();
        session.seekingUntil = now + 6s;
        TankStay(session, false, "walking into sight of " + hidden->GetName());
        Launch(tank, *tankMember, *seen);
        TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: %s walks into sight of %s, which fights from cover (%.1f yards)",
            session.leader.ToString().c_str(), tank.GetName().c_str(), hidden->GetName().c_str(), tank.GetDistance(hidden));
    }

    void Rescue(Session& session, Player& tank, Clock::time_point now)
    {
        // A tank on a civilian or on a unit marked to be held has no fight of its own: it takes what hits the party.
        Creature const* const current = tank.GetVictim() ? tank.GetVictim()->ToCreature() : nullptr;
        bool const sideline = current && (current->IsCivilian() ||
            std::any_of(session.marks.begin(), session.marks.end(), [current](Mark const& mark) { return mark.target == current->GetGUID(); }));
        if (!tank.IsAlive() || (tank.GetVictim() && !sideline) || now < session.nextCast || tank.IsNonMeleeSpellCasted(false))
            return;
        Unit* loose = nullptr;
        std::string victim;
        for (Member const& member : session.members)
            if (Player* player = member.tank && !sideline ? nullptr : ObjectAccessor::FindConnectedPlayer(member.guid))
                for (Unit* attacker : player->getAttackers())
                    if (attacker->IsAlive() && attacker->GetTypeId() == TYPEID_UNIT && tank.IsValidAttackTarget(attacker) &&
                        attacker != current && !attacker->ToCreature()->IsCivilian() &&
                        // a marked unit that broke free is held again by its caster, not pulled off them
                        std::none_of(session.marks.begin(), session.marks.end(), [attacker](Mark const& mark) { return mark.target == attacker->GetGUID(); }) &&
                        (!loose || tank.GetDistance(attacker) < tank.GetDistance(loose)))
                    {
                        loose = attacker;
                        victim = member.name;
                    }
        PlayerbotAI* ai = GET_PLAYERBOT_AI(&tank);
        if (!loose || !ai)
            return;
        session.nextCast = now + 1500ms;
        for (Opener const& opener : KnownOpeners(tank))
            if (tank.GetSpellHistory()->IsReady(opener.spell) && ai->CastSpell(opener.spell, loose))
            {
                TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: %s cast %s on %s, which was hitting %s", session.leader.ToString().c_str(),
                    tank.GetName().c_str(), opener.name, loose->GetName().c_str(), victim.c_str());
                return;
            }
        // On the routes that hold their ground, not past idle units: the party's ranged take it on (the Stockade, north1:
        // chasing a Riverpaw Poacher that shot a mage from Hogger's doorway brought Hogger and his gnolls). But only for
        // 30 seconds of refusals in a fight, not counting those while the party wears the unit down (see WearWatch): a
        // ranged unit that stays in its cell, out of the casters' sight, is never taken on by them (the Stockade's north
        // cells, staging Dec 15, stocks27-dm31-2/-3 and the live binary's hold13-ab1: a Riverpaw Shaman and Poacher hit
        // the healer and a mage from their cell for over eight minutes while the tank refused every 5 seconds). After
        // that the tank goes anyway, so the fight cannot stall.
        if (HoldsGround(session))
            if (Creature* idle = Wakes(tank, *loose))
            {
                if (!session.rescueRefusedSince || session.rescueWatch.Dropping(*loose, now))
                    session.rescueRefusedSince = now;
                if (now - *session.rescueRefusedSince < 30s)
                {
                    TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %s leaves %s (hitting %s) to the party: it is past %s/%u",
                        session.leader.ToString().c_str(), tank.GetName().c_str(), loose->GetName().c_str(), victim.c_str(),
                        idle->GetName().c_str(), idle->GetSpawnId());
                    session.nextCast = now + 5s;
                    return;
                }
                TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: %s goes for %s (hitting %s) past %s/%u: the party has not taken it on in 30 seconds",
                    session.leader.ToString().c_str(), tank.GetName().c_str(), loose->GetName().c_str(), victim.c_str(),
                    idle->GetName().c_str(), idle->GetSpawnId());
            }
        // No opener ready (or in reach): attack it, so the tank's own combat logic takes over.
        if (tank.Attack(loose, true))
        {
            tank.GetMotionMaster()->MoveChase(loose);
            TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: %s attacks %s, which was hitting %s", session.leader.ToString().c_str(),
                tank.GetName().c_str(), loose->GetName().c_str(), victim.c_str());
        }
    }

    // The start of a walk, up to the first point within `reach` of a unit that sees it (two yards up at both ends) and
    // two yards on: a bot steps round the corner of a doorway instead of walking up to the unit through a room full of
    // others (the Stockade's cell rooms, staging Dec 13: a mage following the tank in got killed in there). Nothing if
    // no point of the walk sees it.
    static std::optional<std::vector<Point>> UntilSight(Player& bot, std::vector<Point> const& path, Unit const& to, float reach)
    {
        std::vector<Point> const samples = Sample(path, 1.0f);
        Point const at = At(to);
        for (size_t i = 0; i < samples.size(); ++i)
        {
            Point const& p = samples[i];
            if (Distance(p, at) <= reach && bot.GetMap()->isInLineOfSight(p.x, p.y, p.z + 2.0f, at.x, at.y, at.z + 2.0f,
                    bot.GetPhaseMask(), VMAP::ModelIgnoreFlags::Nothing))
                return std::vector<Point>(samples.begin(), samples.begin() + std::min(samples.size(), i + 3));
        }
        return std::nullopt;
    }

    static void Launch(Player& bot, Member& member, std::vector<Point> const& points)
    {
        Movement::PointsArray spline;
        spline.push_back(G3D::Vector3(bot.GetPositionX(), bot.GetPositionY(), bot.GetPositionZ()));
        for (size_t i = 1; i < points.size(); ++i)
            spline.push_back(G3D::Vector3(points[i].x, points[i].y, points[i].z));
        if (spline.size() < 2)
            return;
        Movement::MoveSplineInit init(&bot);
        init.MovebyPath(spline);
        init.SetWalk(false);
        init.Launch();
        member.spline = bot.movespline->GetId();
    }

    // Healer and ranged bots that are out of reach or sight of the tank close to 15 yards of it; without sight, only to
    // where they see it (see UntilSight). Damage dealers out of the fight also step into sight of what the tank fights.
    void Support(Session& session, Player& tank, Clock::time_point now)
    {
        if (!tank.IsAlive())
            return;
        Unit* const victim = tank.GetVictim();
        for (Member& member : session.members)
        {
            Player* player = member.bot && !member.tank ? Bot(&member) : nullptr;
            if (!player || !player->IsAlive())
                continue;
            OutOfFight(session, member, *player, victim, now);
            if (player->HasUnitState(UNIT_STATE_ROOT | UNIT_STATE_STUNNED | UNIT_STATE_CASTING))
                continue;
            float const distance = player->GetDistance(&tank);
            bool const sight = player->IsWithinLOSInMap(&tank);
            // A healer needs sight of the tank however close it stands: on the Deadmines' Ironclad Cove door (staging,
            // Dec 14), the healer stood 7 yards from the tank behind the door frame and never healed while four Defias
            // elites killed the tank.
            bool const reach = (distance <= (member.healer ? 30.0f : 32.0f) && sight) || (distance <= 8.0f && (sight || !member.healer));
            float const want = sight ? 15.0f : 4.0f;  // without line of sight, come right up to the tank
            if (member.spline && *member.spline == player->movespline->GetId() && !player->movespline->Finalized())
                continue;  // our catch-up move is still running
            member.spline.reset();
            // A bot picks its target only among the attackers it can see (AttackersValue::IsValidTarget), so a damage
            // dealer standing next to the tank can stay out of the fight while the unit hitting the tank is hidden from it.
            // The Deadmines' goblin foundry (staging, Dec 14): both bot mages stood 4 to 12 yards from the tank, out of
            // combat for the 15 seconds a Goblin Overseer took to kill it (OutOfFight logs what such a bot sees).
            if (!member.healer && victim && !player->IsInCombat() && victim->IsInMap(player) && !player->IsWithinLOSInMap(victim) &&
                now >= member.nextSupport && !(HoldsGround(session) && Wakes(*player, *victim)))
            {
                member.nextSupport = now + 3s;
                std::optional<std::vector<Point>> toward = Walk(*player, At(*player), At(*victim), 80.0f);
                std::optional<std::vector<Point>> seen = toward ? UntilSight(*player, *toward, *victim, 30.0f) : std::nullopt;
                // Never past idle units: on the Deadmines' Ironclad Cove dock (staging, Dec 14), a mage stepping into
                // sight of the Defias Squallshaper the tank fought walked up to two Defias Pirates on the beach.
                Creature* idle = seen ? WalkWakes(*player, *seen) : nullptr;
                if (idle)
                    TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %s does not step into sight of %s: the walk passes %s/%u",
                        session.leader.ToString().c_str(), member.name.c_str(), victim->GetName().c_str(), idle->GetName().c_str(),
                        idle->GetSpawnId());
                if (seen && !idle)
                {
                    Launch(*player, member, *seen);
                    TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %s steps into sight of %s, which %s fights (%.1f yards)",
                        session.leader.ToString().c_str(), member.name.c_str(), victim->GetName().c_str(), tank.GetName().c_str(),
                        player->GetDistance(victim));
                    continue;
                }
            }
            if (reach || now < member.nextSupport)
                continue;
            member.nextSupport = now + 3s;
            std::optional<std::vector<Point>> path = Walk(*player, At(*player), At(tank), 120.0f);
            if (!path)
                continue;
            float const length = Length(*path);
            if (length <= want + 1.0f)
                continue;
            if (!sight)
                if (std::optional<std::vector<Point>> seen = UntilSight(*player, *path, tank, member.healer ? 28.0f : 30.0f))
                {
                    Launch(*player, member, *seen);
                    TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %s steps into sight of %s (%.1f yards)", session.leader.ToString().c_str(),
                        member.name.c_str(), tank.GetName().c_str(), distance);
                    continue;
                }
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

    // Debug: a bot still out of combat 4 seconds after the tank started fighting, and what its own target choice sees.
    void OutOfFight(Session& session, Member& member, Player& player, Unit* victim, Clock::time_point now)
    {
        if (!victim || player.IsInCombat() || !victim->IsInMap(&player))
        {
            member.outOfFightSince.reset();
            return;
        }
        if (!member.outOfFightSince)
            member.outOfFightSince = now;
        if (now - *member.outOfFightSince < 4s || now < member.nextOutOfFightNote)
            return;
        member.nextOutOfFightNote = now + 10s;
        PlayerbotAI* ai = GET_PLAYERBOT_AI(&player);
        AiObjectContext* context = ai ? ai->GetAiObjectContext() : nullptr;
        Unit* const dps = context ? context->GetValue<Unit*>("dps target")->Get() : nullptr;
        Unit* const current = context ? context->GetValue<Unit*>("current target")->Get() : nullptr;
        size_t const attackers = context ? context->GetValue<GuidVector>("attackers")->Get().size() : 0;
        TC_LOG_DEBUG("server.legends", "Dungeon Clear [%s]: %s is out of the fight with %s (%.1f yards, %s; state %s, attackers %u, "
            "dps target %s, current target %s, moving %d)", session.leader.ToString().c_str(), member.name.c_str(),
            victim->GetName().c_str(), player.GetDistance(victim), player.IsWithinLOSInMap(victim) ? "in sight" : "no sight",
            !ai ? "none" : ai->GetState() == BOT_STATE_COMBAT ? "combat" : ai->GetState() == BOT_STATE_DEAD ? "dead" : "non-combat",
            uint32(attackers), dps ? dps->GetName().c_str() : "none", current ? current->GetName().c_str() : "none", player.isMoving());
    }

    // The spell a unit is casting or channelling, if any (0 = none).
    static uint32 Casting(Unit const& unit)
    {
        for (CurrentSpellTypes type : { CURRENT_GENERIC_SPELL, CURRENT_CHANNELED_SPELL })
            if (Spell const* spell = unit.GetCurrentSpell(type))
                return spell->GetSpellInfo()->Id;
        return 0;
    }

    // Each member's state (combat, health, mana or rage, distance to the tank and to the tank's target, F when in the
    // target's frontal cone where creature cone spells land, mv when moving, spell being cast), then the tank's target
    // (health, spell being cast, victim), for the staging log.
    std::string Snapshot(Session& session, Player& tank)
    {
        std::ostringstream out;
        Unit* const target = tank.GetVictim();
        for (Member const& member : session.members)
            if (Player* player = ObjectAccessor::FindPlayer(member.guid))
            {
                PlayerbotAI* ai = member.bot ? GET_PLAYERBOT_AI(player) : nullptr;
                Unit* victim = player->GetVictim();
                out << member.name << "[" << (player->IsInCombat() ? "C" : "-")
                    << (ai ? (ai->GetState() == BOT_STATE_COMBAT ? "c" : ai->GetState() == BOT_STATE_DEAD ? "d" : "n") : "h")
                    << " hp" << int(player->GetHealthPct()) << " mp" << (player->GetPowerType() == POWER_MANA ? int(player->GetPowerPct(POWER_MANA)) : -1)
                    << " d" << int(player->GetDistance(&tank)) << (player->IsWithinLOSInMap(&tank) ? "" : " noLoS");
                if (player == &tank)
                    out << " of" << player->GetMaxHealth();
                if (player->GetPowerType() == POWER_RAGE)
                    out << " rg" << player->GetPower(POWER_RAGE) / 10;
                if (target && target->IsInMap(player))
                {
                    if (player != &tank)
                        out << " t" << int(player->GetDistance(target));
                    if (target->HasInArc(float(M_PI) / 2.0f, player))
                        out << " F";
                }
                if (player->isMoving())
                    out << " mv";
                if (uint32 const spell = Casting(*player))
                    out << " cast" << spell;
                out << (victim ? " ->" + victim->GetName() : "") << "] ";
            }
        if (target)
        {
            out << "| " << target->GetName() << " hp" << int(target->GetHealthPct());
            if (uint32 const spell = Casting(*target))
                out << " cast" << spell;
            if (Unit* victim = target->GetVictim())
                out << " ->" << victim->GetName();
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
        if (session.join)
        {
            bool failed = false;
            bool const party = Gather(session, *session.join, failed);
            Move const move = MoveTo(tank, tankMember, *session.join, 3.0f);
            if (move == Move::Failed || failed)
            {
                Pause(session, "The party could not walk back onto " + std::string(session.Current().name) + " (stuck?).");
                return;
            }
            if (move == Move::Arrived && party)
            {
                session.safe = *session.join;
                Enter(session, State::Plan);
            }
            return;
        }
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
        {
            session.travelLeg = std::min(route.size() - 1, at + 40);
            // Not past units put off until the party is closer (see DoPlan): the leg ends 35 yards short of the first.
            for (size_t i = at + 1; i < *session.travelLeg; ++i)
                if (std::any_of(session.deferred.begin(), session.deferred.end(),
                        [&](auto const& unit) { return Distance2d(route[i], unit.second) <= DeferStop; }))
                {
                    session.travelLeg = std::min(*session.travelLeg, std::max(at + 5, i));
                    break;
                }
        }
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

    // The spawn of a game object entry nearest to a point, in this instance (loading its grid if it was unloaded).
    GameObject* FindObject(Map& map, uint32 entry, Point const& near)
    {
        if (GameObject* go = NearestObject(map, entry, near))
            return go;
        auto it = ObjectSpawns.find({map.GetId(), entry});
        if (it == ObjectSpawns.end())
            return nullptr;
        for (Point const& at : it->second)
            if (!map.IsGridLoaded(at.x, at.y))
                map.LoadGrid(at.x, at.y);
        return NearestObject(map, entry, near);
    }

    static GameObject* NearestObject(Map& map, uint32 entry, Point const& near)
    {
        GameObject* best = nullptr;
        float bestDistance = 0.0f;
        for (auto const& spawn : map.GetGameObjectBySpawnIdStore())
            if (GameObject* go = spawn.second; go && go->GetEntry() == entry && go->IsInWorld())
            {
                float const distance = Distance(near, At(*go));
                if (!best || distance < bestDistance)
                {
                    best = go;
                    bestDistance = distance;
                }
            }
        return best;
    }

    static std::string ObjectName(uint32 entry)
    {
        GameObjectTemplate const* info = sObjectMgr->GetGameObjectTemplate(entry);
        return info ? info->name : "game object " + std::to_string(entry);
    }

    // What an interact or wait section still waits for, as seen in this instance; empty once it is done.
    std::string Waiting(Session& session, Segment const& segment, Map& map, Point const& near)
    {
        Point const ref = HasSpots(segment) ? segment.tankSpot : near;
        Observed seen;
        if (segment.door)
        {
            GameObject* door = FindObject(map, segment.door, ref);
            seen.doorName = door ? door->GetName() : ObjectName(segment.door);
            seen.doorOpen = door && door->GetGoState() == GO_STATE_ACTIVE;
        }
        if (segment.encounterData)
        {
            InstanceScript* instance = map.ToInstanceMap() ? map.ToInstanceMap()->GetInstanceScript() : nullptr;
            seen.data = instance ? instance->GetData(segment.encounterData) : 0;
        }
        if (segment.kind == SegmentKind::Wait && segment.boss)
        {
            // Ready once it can be fought (an intro or event has finished), or once it is dead; not before it appears.
            Creature* unit = FindBoss(map, segment.boss);
            CreatureTemplate const* info = sObjectMgr->GetCreatureTemplate(segment.boss);
            seen.unitName = unit ? unit->GetName() : info ? info->Name : "creature " + std::to_string(segment.boss);
            seen.unitReady = unit && (!unit->IsAlive() || !unit->HasUnitFlag(UnitFlags(UNIT_FLAG_NON_ATTACKABLE |
                UNIT_FLAG_NOT_SELECTABLE | UNIT_FLAG_IMMUNE_TO_PC)));
        }
        if (segment.kind == SegmentKind::Interact)
        {
            GameObject* go = FindObject(map, segment.object, ref);
            seen.objectName = go ? go->GetName() : ObjectName(segment.object);
            // Before any use, an object already out of its spawned state was used by someone else (the leader, say).
            // An object whose script leaves the state alone and only makes it unselectable counts as well (Blackfathom
            // Deeps: a Fire of Aku'mai spawns lit and is switched off for selection once used).
            GameObjectTemplateAddon const* addon = sObjectMgr->GetGameObjectTemplateAddon(segment.object);
            uint32 const spawnFlags = addon ? addon->flags : 0;
            bool const changed = go && ((go->GetGOData() && go->GetGoState() != go->GetGOData()->go_state) ||
                (!(spawnFlags & GO_FLAG_NOT_SELECTABLE) && go->HasFlag(GAMEOBJECT_FIELD_FLAGS, GO_FLAG_NOT_SELECTABLE)));
            if (session.uses && (!go || changed || go->getLootState() == GO_ACTIVATED))
                session.objectChanged = true;
            seen.objectChanged = session.objectChanged || changed;
        }
        return Pending(segment, seen);
    }

    // Interact (State::Use): the tank uses the object, up to three times 10 seconds apart, until the result shows.
    // Wait (State::Hold): the party holds. Either pauses once the section's timeout runs out.
    void DoWait(Session& session, Player& tank, Member& tankMember, Map& map, Clock::time_point now)
    {
        Segment const& segment = session.Current();
        std::string const pending = Waiting(session, segment, map, At(tank));
        if (pending.empty())
        {
            Tell(session, std::string(segment.name) + ": done.");
            NextSegment(session);
            return;
        }
        uint32 const timeout = TimeoutSeconds(segment);
        if (now - session.since > std::chrono::seconds(timeout))
        {
            Pause(session, "Still waiting for " + pending + " (" + segment.name + ") after " + std::to_string(timeout) + " seconds.");
            return;
        }
        session.waiting = "waiting for " + pending;
        if (session.state != State::Use || now < session.nextUse || session.uses >= 3)
            return;
        GameObject* go = FindObject(map, segment.object, segment.tankSpot);
        if (!go)
        {
            Pause(session, ObjectName(segment.object) + " for " + segment.name + " is not in this instance.");
            return;
        }
        if (go->HasFlag(GAMEOBJECT_FIELD_FLAGS, GO_FLAG_IN_USE | GO_FLAG_LOCKED | GO_FLAG_INTERACT_COND | GO_FLAG_NOT_SELECTABLE))
        {
            session.waiting = go->GetName() + " cannot be used yet";
            return;
        }
        if (tank.GetDistance(go) > 4.0f)
        {
            Move const move = MoveTo(tank, tankMember, At(*go), 3.0f);
            if (move == Move::Failed)
                Pause(session, tank.GetName() + " could not reach " + go->GetName() + " (stuck?).");
            else
                session.waiting = tank.GetName() + " moving to " + go->GetName();
            return;
        }
        Halt(tank, tankMember);
        tank.SetFacingToObject(go);
        go->Use(&tank);
        ++session.uses;
        session.nextUse = now + 10s;
        // A change right after the use counts even if it does not last: the Deadmines' Defias Cannon (a goober) fires,
        // blasts the Ironclad Cove's door and is back in its spawned state by the next check (staging, Dec 14: three
        // uses, the door gone, and the run paused waiting for the cannon to change).
        if ((go->GetGOData() && go->GetGoState() != go->GetGOData()->go_state) || go->getLootState() == GO_ACTIVATED)
            session.objectChanged = true;
        TC_LOG_INFO("server.legends", "Dungeon Clear [%s]: %s used %s (%u, state %u) at %.1f yards", session.leader.ToString().c_str(),
            tank.GetName().c_str(), go->GetName().c_str(), go->GetEntry(), uint32(go->GetGoState()), tank.GetDistance(go));
        Tell(session, tank.GetName() + " uses " + go->GetName() + ".");
    }

    // Drop: no navmesh path joins the top of the ledge and the landing below. The bots that are still up gather at the
    // top, then each steps off straight to the landing, as a player would; humans drop by themselves. The section is
    // done once every living bot is at the landing and every human is below the top near it.
    void DoDrop(Session& session, Player& tank, Member& tankMember, Clock::time_point now)
    {
        Segment const& segment = session.Current();
        Point const& top = segment.tankSpot;
        Point const& landing = segment.partySpot;
        bool upstairs = false;  // a living bot has not stepped off yet
        bool atTop = true;
        bool failed = false;
        size_t slot = 0;
        for (Member& member : session.members)
        {
            Player* player = member.bot ? Bot(&member) : nullptr;
            if (!player || !player->IsAlive() || member.dropped)
                continue;
            upstairs = true;
            Move const move = member.tank ? MoveTo(tank, tankMember, top, 1.5f) :
                MoveTo(*player, member, Formation(*player, member, top, ++slot), 2.5f);
            atTop &= move == Move::Arrived;
            failed |= move == Move::Failed;
        }
        if (failed)
        {
            Pause(session, "The party could not reach the top of " + segment.name + " (stuck?).");
            return;
        }
        std::string who;
        if (upstairs && (!atTop || !HumansNear(session, top, who)))
        {
            session.waiting = atTop ? "waiting for " + who : std::string("gathering at the top");
            return;
        }
        if (upstairs)
        {
            for (Member& member : session.members)
            {
                Player* player = member.bot ? Bot(&member) : nullptr;
                if (!player || !player->IsAlive() || member.dropped)
                    continue;
                Halt(*player, member);
                Movement::MoveSplineInit init(player);
                init.MoveTo(landing.x, landing.y, landing.z, false);
                init.SetWalk(false);
                init.Launch();
                member.spline = player->movespline->GetId();
                member.destination = landing;
                member.dropped = true;
            }
            if (!session.dropSince)
            {
                session.dropSince = now;
                Tell(session, "the party drops down at " + segment.name + "; follow it down.");
            }
            return;
        }
        // Everyone has stepped off: bots walk to the landing (a fight below may have moved them), humans come down.
        bool down = true;
        for (Member& member : session.members)
        {
            Player* player = ObjectAccessor::FindConnectedPlayer(member.guid);
            if (!player || !player->IsAlive())
                continue;
            if (!member.bot)
            {
                if (player->GetPositionZ() > top.z - 2.0f || Distance2d(At(*player), landing) > 15.0f)
                {
                    down = false;
                    session.waiting = "waiting for " + member.name + " to drop down";
                }
                continue;
            }
            if (member.spline && *member.spline == player->movespline->GetId() && !player->movespline->Finalized())
            {
                down = false;  // still in the air
                continue;
            }
            Move const move = MoveTo(*player, member, landing, 4.0f);
            down &= move == Move::Arrived;
            if (move == Move::Failed)
            {
                Pause(session, member.name + " did not get down " + segment.name + " (stuck?).");
                return;
            }
        }
        if (down)
        {
            for (Member& member : session.members)
            {
                member.dropped = false;
                member.destination.reset();
            }
            session.safe = landing;
            Tell(session, segment.name + ": everyone is down.");
            NextSegment(session);
            return;
        }
        if (session.dropSince && now - *session.dropSince > 60s)
            Pause(session, "Not everyone got down " + segment.name + " within a minute (" + session.waiting + ").");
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
        // A boss held in a scripted stun (Foe Reaper 5000 until his Defias Watchers die) cannot be pulled yet.
        if (boss->HasUnitState(UNIT_STATE_STUNNED) && !boss->IsInCombat())
        {
            session.waiting = boss->GetName() + " is not active yet";
            if (now - session.since > 120s)
                Pause(session, boss->GetName() + " is not active yet (an event may have to happen first).");
            return;
        }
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

    // A lock any player opens with a click: no key item and no profession skill (Deadmines: the Defias Cannon's
    // quick-open lock). The tank's Use goes past the lock; a chest or a door that needs a key does not qualify.
    static bool OpenLock(uint32 lockId)
    {
        if (!lockId)
            return true;
        LockEntry const* lock = sLockStore.LookupEntry(lockId);
        if (!lock)
            return false;
        for (uint8 i = 0; i < MAX_LOCK_CASE; ++i)
        {
            if (lock->Type[i] == LOCK_KEY_ITEM)
                return false;
            if (lock->Type[i] == LOCK_KEY_SKILL && (lock->Skill[i] || SkillByLockType(LockType(lock->Index[i])) != SKILL_NONE))
                return false;
        }
        return true;
    }

    // Checks that need game data: the map and difficulty exist, and every creature entry does.
    static std::vector<std::string> GameChecks(Route const& route)
    {
        std::vector<std::string> problems;
        MapEntry const* entry = sMapStore.LookupEntry(route.map);
        if (!entry || !entry->IsDungeon())
            problems.push_back("map " + std::to_string(route.map) + " is not a dungeon");
        else if (!sDBCManager.GetMapDifficultyData(route.map, Difficulty(route.difficulty)))
            problems.push_back("map " + std::to_string(route.map) + " has no difficulty " + std::to_string(route.difficulty));
        for (size_t i = 0; i < route.segments.size(); ++i)
        {
            Segment const& segment = route.segments[i];
            std::vector<uint32> entries = segment.entries;
            entries.insert(entries.end(), segment.avoid.begin(), segment.avoid.end());
            if (segment.boss)
                entries.push_back(segment.boss);
            for (uint32 creature : entries)
                if (!sObjectMgr->GetCreatureTemplate(creature))
                    problems.push_back("segment " + std::to_string(i) + ": creature " + std::to_string(creature) + " does not exist");
            std::string const where = "segment " + std::to_string(i) + ": ";
            for (uint32 object : {segment.object, segment.door})
            {
                if (!object)
                    continue;
                GameObjectTemplate const* info = sObjectMgr->GetGameObjectTemplate(object);
                if (!info)
                {
                    problems.push_back(where + "game object " + std::to_string(object) + " does not exist");
                    continue;
                }
                // A bot can use doors, buttons and goobers that need no key or spell; chests and locked objects need a player.
                if (object == segment.object && ((info->type != GAMEOBJECT_TYPE_DOOR && info->type != GAMEOBJECT_TYPE_BUTTON &&
                    info->type != GAMEOBJECT_TYPE_GOOBER) || !OpenLock(info->GetLockId())))
                    problems.push_back(where + info->name + " (" + std::to_string(object) + ") is not a door, button or goober a bot can use");
                float nearest = -1.0f;
                for (auto const& [spawn, data] : sObjectMgr->GetAllGOData())
                    if (data.id == object && data.mapid == route.map)
                    {
                        float const d = object == segment.object ? Distance2d(segment.tankSpot, {data.posX, data.posY, data.posZ}) : 0.0f;
                        if (nearest < 0.0f || d < nearest)
                            nearest = d;
                    }
                if (nearest < 0.0f)
                    problems.push_back(where + info->name + " (" + std::to_string(object) + ") has no spawn on map " + std::to_string(route.map));
                else if (object == segment.object && nearest > 10.0f)
                    problems.push_back(where + "the tank spot is " + std::to_string(int(nearest)) + " yards from " + info->name +
                        " (at most 10)");
            }
        }
        return problems;
    }

    // GM survey aid: the route's geometry check, from where the GM stands, for the loaded route of this map and
    // difficulty (even one switched off by LegendsBots.DungeonClear.Routes).
    bool CheckHere(ChatHandler& chat, Player& gm)
    {
        Map* map = gm.GetMap();
        std::shared_ptr<Route const> route = Find(map->GetId(), map->GetDifficulty(), At(gm), false);
        if (!route)
            return Reply(chat, "No route is loaded for this map and difficulty.");
        Reply(chat, "Route check: " + route->name + (Filter.Allows(route->map, route->difficulty) ? "" : " (switched off)") + ".");
        LoadRouteGrids(*map, *route, ObjectSpawns);
        size_t problems = 0;
        std::optional<Point> previous;  // where the last segment left the party
        for (size_t i = 0; i < route->segments.size(); ++i)
        {
            Segment const& segment = route->segments[i];
            std::string const where = "segment " + std::to_string(i) + " (" + segment.name + ")";
            std::vector<std::pair<Point, Point>> legs;
            if (HasSpots(segment))
            {
                // A drop's landing is reached by stepping off, not over the navmesh: the next section's first leg
                // starts there and shows that it is on the navmesh.
                if (previous && segment.kind != SegmentKind::Drop)
                    legs.push_back({*previous, segment.partySpot});
                if (previous)
                    legs.push_back({*previous, segment.tankSpot});
                if (segment.kind == SegmentKind::Boss && !FindBoss(*map, segment.boss))
                    Reply(chat, where + ": the boss is not in this instance (dead, or another phase).");
            }
            if (segment.kind == SegmentKind::Interact || segment.kind == SegmentKind::Wait)
            {
                Point const near = HasSpots(segment) ? segment.tankSpot : previous ? *previous : At(gm);
                if (segment.object && !FindObject(*map, segment.object, near))
                    Reply(chat, where + ": " + ObjectName(segment.object) + " is not in this instance.");
                if (segment.door && !FindObject(*map, segment.door, near))
                    Reply(chat, where + ": " + ObjectName(segment.door) + " is not in this instance.");
            }
            else if (segment.kind == SegmentKind::Path)
            {
                if (previous && !segment.anchors.empty() && Distance(*previous, segment.anchors.front()) > 1.0f)
                    legs.push_back({*previous, segment.anchors.front()});
                for (size_t j = 0; j + 1 < segment.anchors.size(); ++j)
                    legs.push_back({segment.anchors[j], segment.anchors[j + 1]});
            }
            float length = 0.0f;
            size_t failed = 0;
            for (auto const& leg : legs)
            {
                std::string why;
                if (auto walk = Walk(gm, leg.first, leg.second, 400.0f, &why))
                    length += Length(*walk);
                else
                {
                    ++failed;
                    Reply(chat, where + ": " + Text(leg.first) + " to " + Text(leg.second) + ": " + why + ".");
                }
            }
            problems += failed;
            if (!failed)
                Reply(chat, where + ": " + std::to_string(legs.size()) + " legs, " + std::to_string(int(length)) + " yards, ok.");
            if (HasSpots(segment))
                previous = segment.partySpot;
            else if (!segment.anchors.empty())
                previous = segment.anchors.back();
        }
        return Reply(chat, problems ? "Route check: " + std::to_string(problems) + " legs failed." : std::string("Route check: all legs walk."));
    }

    // GM survey aid: the ground path Dungeon Clear would walk from the GM to a point, with its points.
    bool PathHere(ChatHandler& chat, Player& gm, Point const& to)
    {
        std::string why;
        auto walk = Walk(gm, At(gm), to, 1000.0f, &why);
        if (!walk)
            return Reply(chat, "No ground path from " + Text(At(gm)) + " to " + Text(to) + ": " + why + ".");
        Reply(chat, "Ground path, " + std::to_string(int(Length(*walk))) + " yards, " + std::to_string(walk->size()) + " points:");
        for (size_t i = 0; i < walk->size(); i += 8)
        {
            std::string points;
            for (size_t j = i; j < std::min(walk->size(), i + 8); ++j)
                points += (j == i ? "" : " ") + Text((*walk)[j]);
            Reply(chat, points);
        }
        return true;
    }

    // The route for this map and difficulty; on a shared map, the wing nearest to `at`. `allowed`: only routes
    // LegendsBots.DungeonClear.Routes lets run (a GM's check also sees switched-off routes).
    std::shared_ptr<Route const> Find(uint32 map, uint32 difficulty, Point const& at, bool allowed) const
    {
        if (allowed && !Filter.Allows(map, difficulty))
            return nullptr;
        std::vector<std::shared_ptr<Route const>> found;
        std::vector<Route const*> wings;
        for (auto const& route : Loaded)
            if (route->map == map && route->difficulty == difficulty)
            {
                found.push_back(route);
                wings.push_back(route.get());
            }
        return found.empty() ? nullptr : found[ChooseWing(wings, at)];
    }

    std::string Supported() const
    {
        std::string supported;
        for (auto const& route : Loaded)
            if (Filter.Allows(route->map, route->difficulty))
                supported += (supported.empty() ? "" : "; ") + route->name;
        return supported.empty() ? "none" : supported;
    }

    struct Respecced
    {
        ObjectGuid bot;
        std::string name;
        std::string back;  // the whisper that switches it back
    };

    bool Enabled = false;
    std::map<ObjectGuid, Respecced> Respecs;  // by leader: the bot switched to tank for the next run
    std::map<ObjectGuid, std::string> LastRun;  // by leader: how the last finished run ended
    std::vector<std::shared_ptr<Route const>> Loaded;
    ObjectSpawnMap ObjectSpawns;
    RouteFilter Filter;
    Clock::time_point NextTick;
    std::map<ObjectGuid, Session> Sessions;
    bool CrowdControlEnabled = true;
    RouteFilter HoldRoutes;  // routes whose tank holds its ground (LegendsBots.DungeonClear.HoldPullSpot)
    std::vector<std::vector<Point>> const* Ticking = nullptr;  // the route of the session being ticked (MoveTo)
};
}

#endif
