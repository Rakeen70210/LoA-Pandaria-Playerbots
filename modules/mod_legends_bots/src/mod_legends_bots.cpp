#include "PartyRecruitmentPolicy.h"

#include "Chat.h"
#include "ChatTextHandlers.h"
#include "Config.h"
#include "Event.h"
#include "Group.h"
#include "InviteToGroupAction.h"
#include "LFG.h"
#include "LfgRecruitment.h"
#include "Log.h"
#include "Map.h"
#include "ModuleContent.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "PlayerbotSpec.h"
#include "Playerbots.h"
#include "RBAC.h"
#include "ScriptMgr.h"
#include "SocialMgr.h"
#include "WorldSession.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>

namespace
{
using namespace LegendsBots::Recruitment;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

struct Request
{
    LfgRecruitment::Ticket ticket;
    ObjectGuid group;
    Clock::time_point deadline;
};

std::mutex IntakeMutex;
bool Enabled = false; // Guarded with the queue; only the world thread reloads and drains it.
bool ChatAliasEnabled = false;
std::deque<Request> Pending;
std::unordered_map<ObjectGuid, Clock::time_point> Cooldowns;

Role SpecRole(Player* player)
{
    if (!player || player->GetSpecialization() == SPEC_NONE)
        return Role::Unknown;
    return PlayerBotSpec::IsTank(player, true) ? Role::Tank :
        PlayerBotSpec::IsHeal(player, true) ? Role::Healer : Role::Damage;
}

Role OccupiedRole(Group::MemberSlot const& member)
{
    switch (member.roles & (lfg::PLAYER_ROLE_TANK | lfg::PLAYER_ROLE_HEALER | lfg::PLAYER_ROLE_DAMAGE))
    {
        case lfg::PLAYER_ROLE_TANK:   return Role::Tank;
        case lfg::PLAYER_ROLE_HEALER: return Role::Healer;
        case lfg::PLAYER_ROLE_DAMAGE: return Role::Damage;
        case 0: return SpecRole(ObjectAccessor::FindPlayer(member.guid));
        default: return Role::Unknown;
    }
}

std::vector<Role> Occupied(Player* leader)
{
    std::vector<Role> roles;
    if (Group* group = leader->GetGroup())
        for (auto const& member : group->GetMemberSlots())
            roles.push_back(OccupiedRole(member));
    else
        roles.push_back(SpecRole(leader));
    return roles;
}

bool Available(Player* player)
{
    return player && player->IsInWorld() && player->GetSession() && !player->GetSession()->isLogingOut() &&
        player->IsAlive() && !player->IsInCombat() && !player->IsBeingTeleported() &&
        !player->GetMap()->Instanceable() && !player->InBattleground() && !player->InArena() &&
        !player->InBattlegroundQueue() && !player->IsUsingLfg() && !player->GetGroupInvite();
}

ObjectGuid GroupIdentity(Player* player)
{
    Group* group = player->GetGroup();
    return group ? group->GetGUID() : ObjectGuid::Empty;
}

bool CanRecruit(Player* leader, ObjectGuid expectedGroup)
{
    if (!Available(leader) || leader->GetSession()->IsBot() || GET_PLAYERBOT_AI(leader) ||
        !leader->CanSpeak() || GroupIdentity(leader) != expectedGroup)
        return false;
    Group* group = leader->GetGroup();
    if (!group)
        return true;
    if (!group->IsLeader(leader->GetGUID()) || group->isRaidGroup() || group->isLFGGroup() ||
        group->isBGGroup() || group->isBFGroup())
        return false;
    for (auto const& slot : group->GetMemberSlots())
        if (Player* member = ObjectAccessor::FindPlayer(slot.guid))
            if (member->GetMap()->Instanceable() || member->IsBeingTeleported())
                return false;
    return true;
}

PlayerbotAI* Recruitable(Player* leader, Player* bot)
{
    if (!Available(bot) || !bot->GetSession()->IsBot() || bot->GetGroup() || bot->GetOriginalGroup() ||
        bot->GetGuildId() || bot->GetTeam() != leader->GetTeam() || bot->GetMap() != leader->GetMap() ||
        !bot->InSamePhase(leader) || bot->GetDistance(leader) > sPlayerbotAIConfig->sightDistance ||
        !bot->GetSocial() || bot->GetSocial()->HasIgnore(leader->GetGUID()))
        return nullptr;
    int levelGap = std::abs(int(bot->GetLevel()) - int(leader->GetLevel()));
    if (levelGap > 4 || (leader->GetLevel() == DEFAULT_MAX_LEVEL && levelGap != 0))
        return nullptr;
    PlayerbotAI* ai = GET_PLAYERBOT_AI(bot);
    return ai && !ai->GetMaster() && sRandomPlayerbotMgr->IsRandomBot(bot) &&
        (!bot->IsGameMaster() || leader->IsGameMaster()) &&
        ai->GetSecurity()->CheckLevelFor(PLAYERBOT_SECURITY_INVITE, true, leader) ? ai : nullptr;
}

void ClearFailedInvite(Player* leader, Player* bot)
{
    Group* pending = bot->GetGroupInvite();
    if (!pending || pending->GetLeaderGUID() != leader->GetGUID())
        return;
    if (pending->IsCreated())
        pending->RemoveInvite(bot); // Never disband a pre-existing group to roll back a single invite.
    else if (leader->GetGroupInvite() == pending)
    {
        bot->UninviteFromGroup();
        if (!leader->GetGroup() && !leader->GetGroupInvite())
            leader->RemoveFlag(PLAYER_FIELD_PLAYER_FLAGS, PLAYER_FLAGS_GROUP_LEADER);
    }
}

void Execute(Request const& request)
{
    if (Clock::now() >= request.deadline || request.ticket->Cancelled || !sPlayerbotAIConfig->enabled)
        return;
    Player* leader = ObjectAccessor::FindPlayer(request.ticket->Requester);
    if (!leader)
        return;
    ChatHandler chat(leader->GetSession());
    ObjectGuid expectedGroup = request.group;
    if (!CanRecruit(leader, expectedGroup))
    {
        chat.SendSysMessage("Recruitment requires a solo player or normal party leader, able to chat, outdoors and out of combat and queues.");
        return;
    }

    std::vector<Candidate> candidates;
    std::unordered_map<Guid, ObjectGuid> botGuids;
    if (SelectPartyRecruits(Occupied(leader), {}).status == Status::Ready)
        for (Player* bot : sRandomPlayerbotMgr->GetPlayerBotsSnapshot())
        {
            if (!Recruitable(leader, bot))
                continue;
            ObjectGuid guid = bot->GetGUID();
            if (!botGuids.emplace(guid.GetRawValue(), guid).second)
                continue;
            candidates.push_back({guid.GetRawValue(), SpecRole(bot),
                static_cast<uint32>(bot->GetDistance(leader) * 100.0f),
                static_cast<uint32>(std::abs(int(bot->GetLevel()) - int(leader->GetLevel()))), true});
        }

    // The world update is serialized. Each invite is consumed or removed before another
    // candidate/request is processed; no reservation, invite, or game pointer spans ticks.
    std::string joined;
    constexpr char const* roleNames[] = {"tank", "healer", "DPS"};
    for (unsigned attempts = 0; attempts < 4; ++attempts)
    {
        if (request.ticket->Cancelled || !CanRecruit(leader, expectedGroup))
            break;
        Plan plan = SelectPartyRecruits(Occupied(leader), candidates);
        if (plan.selected.empty())
            break;
        Guid const selected = plan.selected.front();
        auto pick = std::find_if(candidates.begin(), candidates.end(), [selected](Candidate const& candidate)
        {
            return candidate.guid == selected;
        });
        if (pick == candidates.end())
            break;
        pick->eligible = false;
        Player* bot = ObjectAccessor::FindPlayer(botGuids.at(selected));
        PlayerbotAI* ai = Recruitable(leader, bot);
        if (!ai || SpecRole(bot) != pick->role)
            continue;
        InviteToGroupAction invite(ai);
        if (!invite.Invite(leader, bot, request.ticket))
        {
            ClearFailedInvite(leader, bot);
            continue;
        }
        ai->DoSpecificAction("accept invitation", Event("accept invitation", leader->GetGUID()), true);
        Group* group = leader->GetGroup();
        if (!group || bot->GetGroup() != group || !group->IsMember(bot->GetGUID()))
        {
            ClearFailedInvite(leader, bot);
            continue;
        }
        expectedGroup = group->GetGUID();
        if (ai->GetMaster() == leader)
        {
            if (!joined.empty())
                joined += ", ";
            joined += bot->GetName() + " (" + roleNames[static_cast<unsigned>(pick->role)] + ")";
        }
        else
        {
            chat.SendSysMessage("Recruitment stopped: a bot joined but its control could not be confirmed.");
            break;
        }
    }

    Plan const final = SelectPartyRecruits(Occupied(leader), {});
    if (!joined.empty())
        chat.PSendSysMessage("Recruited: %s.", joined.c_str());
    if (final.status == Status::Ready)
        chat.PSendSysMessage("Unfilled roles: %u tank, %u healer, %u DPS.", final.missing[0], final.missing[1], final.missing[2]);
    else if (final.status == Status::UnknownOccupiedRole)
        chat.SendSysMessage("Recruitment needs a known role for each occupied seat. Assign party roles first.");
    else if (final.status == Status::IncompatibleComposition)
        chat.SendSysMessage("This party's current roles do not fit a 1 tank, 1 healer, 3 DPS composition.");
    else if (joined.empty())
        chat.SendSysMessage("Your party is already full.");
}

class LegendsRecruitmentWorld : public WorldScript
{
public:
    LegendsRecruitmentWorld() : WorldScript("LegendsRecruitmentWorld") { }

    void OnConfigLoad(bool /*reload*/) override
    {
        ModuleConfig::Load("mod_legends_bots");
        std::lock_guard<std::mutex> lock(IntakeMutex);
        Enabled = sConfigMgr->GetBoolDefault("LegendsBots.Enable", false) &&
            sConfigMgr->GetBoolDefault("LegendsBots.Recruit", false);
        ChatAliasEnabled = Enabled && sConfigMgr->GetBoolDefault("LegendsBots.ChatAlias", false);
        if (!Enabled)
        {
            Pending.clear();
            Cooldowns.clear();
        }
        TC_LOG_INFO("server.loading", "mod_legends_bots: recruitment %s, $lfg say/party alias %s",
            Enabled ? "enabled" : "disabled", ChatAliasEnabled ? "enabled" : "disabled");
    }

    void OnUpdate(uint32 /*diff*/) override
    {
        Request request;
        {
            std::lock_guard<std::mutex> lock(IntakeMutex);
            if (!Enabled || Pending.empty())
                return;
            request = std::move(Pending.front());
            Pending.pop_front();
        }
        Execute(request);
    }
};

class LegendsRecruitmentCommands : public CommandScript
{
public:
    LegendsRecruitmentCommands() : CommandScript("LegendsRecruitmentCommands") { }

    std::vector<ChatCommand> GetCommands() const override
    {
        static std::vector<ChatCommand> subcommands = {
            { "recruit", &HandleRecruit, rbac::RBAC_PERM_COMMAND_COMMANDS, Trinity::ChatCommands::Console::No },
        };
        return {{ "legends", subcommands, rbac::RBAC_PERM_COMMAND_COMMANDS, Trinity::ChatCommands::Console::No }};
    }

    static bool HandleRecruit(ChatHandler* handler, char const* args)
    {
        if (args && *args)
            return false;
        Player* leader = handler->GetSession()->GetPlayer();
        std::lock_guard<std::mutex> lock(IntakeMutex);
        if (!Enabled || !sPlayerbotAIConfig->enabled)
            handler->SendSysMessage("Legends recruitment is disabled.");
        else
        {
            auto const now = Clock::now();
            for (auto it = Cooldowns.begin(); it != Cooldowns.end(); )
                if (it->second <= now)
                    it = Cooldowns.erase(it);
                else
                    ++it;
            ObjectGuid const guid = leader->GetGUID();
            if (Cooldowns.count(guid))
                handler->SendSysMessage("Please wait before requesting more recruits.");
            else if (Pending.size() >= 16 || Cooldowns.size() >= 128)
                handler->SendSysMessage("Recruitment is busy; try again shortly.");
            else
            {
                Cooldowns.emplace(guid, now + 5s);
                Pending.push_back({LfgRecruitment::Capture(guid), GroupIdentity(leader), now + 3s});
            }
        }
        return true;
    }
};

void RecruitFromChat(Player* player)
{
    ChatHandler handler(player->GetSession());
    LegendsRecruitmentCommands::HandleRecruit(&handler, nullptr);
}

ChatTextHandlers::Handler MatchRecruitmentChat(Player* player, std::string const& message)
{
    if (message != "$lfg" || player->GetSession()->IsBot() || GET_PLAYERBOT_AI(player))
        return nullptr;
    std::lock_guard<std::mutex> lock(IntakeMutex);
    return ChatAliasEnabled ? &RecruitFromChat : nullptr;
}
}

void AddSC_mod_legends_bots()
{
    new LegendsRecruitmentWorld();
    new LegendsRecruitmentCommands();
    ChatTextHandlers::Register(&MatchRecruitmentChat);
}
