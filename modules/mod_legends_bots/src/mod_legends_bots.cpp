#include "PartyRecruitmentPolicy.h"
#include "Companion/ChatRuntime.h"
#include "Companion/Runtime.h"
#include "DungeonClear/Runtime.h"
#include "Conversation/LocalConversation.h"
#include "Orders/ChatOrderPolicy.h"
#include "Sage/RealmFacts.h"

#include "AttackActions.h"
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

LegendsBots::Companion::Runtime Companion;
LegendsBots::Companion::Chat CompanionTalk(Companion);
LegendsBots::DungeonClear::Runtime DungeonClear;

// The companion migrations preserve data when switched off.
ModuleContentRegistrar const CompanionStorage({
    { "mod_legends_bots", "Companion", { "LegendsBots.CompanionStorage" }, false, ModuleContentDatabase::Characters },
    { "mod_legends_bots", "CompanionMemory", { "LegendsBots.CompanionStorage", "LegendsBots.CompanionMemoryStorage" }, false, ModuleContentDatabase::Characters },
    // After the two above, so changing the routes never re-applies the companion migrations before it.
    { "mod_legends_bots", "DungeonRoutes", { "LegendsBots.DungeonRoutes" }, false, ModuleContentDatabase::World },
    // Last: switching roles on or off re-applies nothing else, and re-applying its
    // CREATE TABLE IF NOT EXISTS (or no-op uninstall) after a route change is harmless.
    { "mod_legends_bots", "CompanionRole", { "LegendsBots.CompanionStorage", "LegendsBots.CompanionRoleStorage" }, false, ModuleContentDatabase::Characters },
    // Last for the same reason: chat queue, personalities and shared history.
    { "mod_legends_bots", "CompanionChat", { "LegendsBots.CompanionStorage", "LegendsBots.CompanionChatStorage" }, false, ModuleContentDatabase::Characters },
});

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

namespace Orders = LegendsBots::Orders;
using Orders::Intent;
struct ChatOrder
{
    Intent intent;
    ObjectGuid sender;
    ObjectGuid bot;
    ObjectGuid group;
    ObjectGuid target;
    bool party;
    Clock::time_point deadline;
};

// All directed intake, reload, logout and drain run on the world thread.
bool OrdersEnabled = false;
std::deque<ChatOrder> PendingOrders;

namespace Conversation = LegendsBots::Conversation;
bool ConversationEnabled = false;
Conversation::Queue<ObjectGuid> PendingTalk;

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

bool OrderParticipant(Player* player)
{
    return player && player->IsInWorld() && player->IsAlive() && !player->IsBeingTeleported() &&
        player->GetSession() && !player->GetSession()->isLogingOut();
}

bool HumanSender(Player* player)
{
    return player && player->GetSession() && !player->GetSession()->IsBot() && !GET_PLAYERBOT_AI(player);
}

bool InOrderParty(Player* player, Group* group)
{
    // Normal parties use the Original slot; GetGroup() prefers any active instance group.
    return group && player->GetOriginalGroup() == group && player->GetGroup() == group &&
        !group->isRaidGroup() && !group->isBGGroup() && !group->isBFGroup() && !group->isLFGGroup();
}

bool LeadsOrderParty(Player* sender, Group* group)
{
    return InOrderParty(sender, group) && group->IsLeader(sender->GetGUID());
}

PlayerbotAI* CanOrder(Player* sender, Player* bot, bool party, ObjectGuid expectedGroup)
{
    if (!HumanSender(sender) || !OrderParticipant(sender) || !sender->CanSpeak() || sender->HasAura(1852) ||
        !OrderParticipant(bot) || !bot->GetSession()->IsBot() || !sender->InSamePhase(bot) ||
        sender->GetMap() != bot->GetMap() || GroupIdentity(sender) != expectedGroup)
        return nullptr;

    Group* group = sender->GetGroup();
    bool const sameParty = InOrderParty(bot, group);
    if (party && (!LeadsOrderParty(sender, group) || !sameParty))
        return nullptr;

    PlayerbotAI* ai = GET_PLAYERBOT_AI(bot);
    if (!ai || ai->GetMaster() != sender)
        return nullptr;

    auto* ownerMgr = GET_PLAYERBOT_MGR(sender);
    bool const owned = ownerMgr && ownerMgr->GetPlayerBot(bot->GetGUID()) == bot;
    bool const controlledRecruit = sameParty && LeadsOrderParty(sender, group) &&
        sRandomPlayerbotMgr->GetPlayerBot(bot->GetGUID()) == bot && sRandomPlayerbotMgr->IsRandomBot(bot);
    if (!owned && !controlledRecruit)
        return nullptr;

    auto* security = ai->GetSecurity();
    return security->CheckLevelFor(PLAYERBOT_SECURITY_INVITE, true, sender) &&
        security->CheckLevelFor(PLAYERBOT_SECURITY_ALLOW_ALL, true, sender) ? ai : nullptr;
}

Unit* OrderTarget(Player* sender, Player* bot, ObjectGuid guid)
{
    if (!guid || sender->GetTarget() != guid)
        return nullptr;
    Unit* target = sender->GetSelectedUnit();
    if (!target || target->GetGUID() != guid || !target->IsInWorld() || !target->IsAlive() ||
        target->GetMap() != bot->GetMap() || !sender->InSamePhase(target) || !bot->InSamePhase(target) ||
        !sender->IsHostileTo(target) || bot->IsFriendlyTo(target) || !sender->IsValidAttackTarget(target) ||
        !bot->IsValidAttackTarget(target))
        return nullptr;
    return target;
}

Intent ParseOrder(std::string const& text)
{
    return Orders::Parse(text, sPlayerbotAIConfig->commandPrefix, sPlayerbotAIConfig->commandSeparator);
}

void QueueChatOrder(Player* sender, Player* receiver, Group* party, std::string const& text)
{
    Intent const intent = ParseOrder(text);
    if (!OrdersEnabled || !sPlayerbotAIConfig->enabled || intent == Intent::None ||
        (party && !LeadsOrderParty(sender, party)))
        return;

    ObjectGuid const group = GroupIdentity(sender);
    ObjectGuid const target = intent == Intent::Attack ? sender->GetTarget() : ObjectGuid::Empty;
    auto const deadline = Clock::now() + 2s;
    auto const queue = [&](Player* bot)
    {
        if (!CanOrder(sender, bot, party != nullptr, group) ||
            (intent == Intent::Attack && !OrderTarget(sender, bot, target)))
            return;

        ObjectGuid const botGuid = bot->GetGUID();
        auto const existing = std::find_if(PendingOrders.begin(), PendingOrders.end(),
            [botGuid](ChatOrder const& item) { return item.bot == botGuid; });
        if (intent == Intent::Cancel)
        {
            if (existing != PendingOrders.end() && existing->sender == sender->GetGUID())
                PendingOrders.erase(existing);
            return;
        }
        ChatOrder const order{intent, sender->GetGUID(), botGuid, group, target, party != nullptr, deadline};
        if (existing != PendingOrders.end())
            *existing = order;
        else if (PendingOrders.size() < 64)
            PendingOrders.push_back(order);
    };
    if (party)
        for (GroupReference* ref = party->GetFirstMember(); ref; ref = ref->next())
            queue(ref->GetSource());
    else
        queue(receiver);
}

ChatTextHandlers::Directed::Handler MatchChatOrder(Player* sender, Player* receiver, Group*, std::string const& text)
{
    if (!OrdersEnabled || !sPlayerbotAIConfig->enabled || !HumanSender(sender) || ParseOrder(text) == Intent::None ||
        (receiver && (!receiver->GetSession() || !receiver->GetSession()->IsBot() || !GET_PLAYERBOT_AI(receiver))))
        return nullptr;
    return &QueueChatOrder;
}

void DrainChatOrders()
{
    auto const now = Clock::now();
    for (unsigned i = 0; i < 16 && !PendingOrders.empty(); ++i)
    {
        ChatOrder const order = PendingOrders.front();
        PendingOrders.pop_front();
        if (!OrdersEnabled || !sPlayerbotAIConfig->enabled || order.deadline <= now)
            continue;
        Player* sender = ObjectAccessor::FindPlayer(order.sender);
        Player* bot = ObjectAccessor::FindPlayer(order.bot);
        PlayerbotAI* ai = CanOrder(sender, bot, order.party, order.group);
        if (!ai)
            continue;
        switch (order.intent)
        {
            case Intent::Follow: ai->DoSpecificAction("follow chat shortcut", Event("legends order", "", sender)); break;
            case Intent::Stay: ai->DoSpecificAction("stay chat shortcut", Event("legends order", "", sender)); break;
            case Intent::Attack:
                if (Unit* target = OrderTarget(sender, bot, order.target))
                    AttackMyTargetAction(ai).ExecuteCapturedTarget(target);
                break;
            case Intent::None:
            case Intent::Cancel: break;
        }
    }
}

bool CanTalk(Player* sender, Player* bot, ObjectGuid group)
{
    if (!CanOrder(sender, bot, false, group) ||
        sender->GetSession()->GetAccountId() != bot->GetSession()->GetAccountId() ||
        sender->GetTeam() != bot->GetTeam() || !bot->GetSocial() || bot->GetSocial()->HasIgnore(sender->GetGUID()) ||
        !sender->GetSocial() || sender->GetSocial()->HasIgnore(bot->GetGUID()))
        return false;
    auto* owner = GET_PLAYERBOT_MGR(sender);
    return owner && owner->GetPlayerBot(bot->GetGUID()) == bot;
}

void QueueTalk(Player* sender, Player* bot, Group*, std::string const& text)
{
    auto const topic = Conversation::Parse(text);
    ObjectGuid const group = GroupIdentity(sender);
    if (topic && CanTalk(sender, bot, group))
        PendingTalk.Push(sender->GetGUID(), bot->GetGUID(), group,
            sender->GetSession()->GetAccountId(), *topic, Clock::now());
}

ChatTextHandlers::Directed::Handler MatchTalk(Player* sender, Player* receiver, Group* group, std::string const& text)
{
    if (!ConversationEnabled || !sPlayerbotAIConfig->enabled || group || !receiver ||
        !receiver->GetSession() || !receiver->GetSession()->IsBot() || !GET_PLAYERBOT_AI(receiver) ||
        !HumanSender(sender) || !Conversation::Matches(text))
        return nullptr;
    return &QueueTalk;
}

void DrainTalk()
{
    if (!ConversationEnabled || !sPlayerbotAIConfig->enabled)
    {
        PendingTalk.Clear();
        return;
    }
    for (unsigned i = 0; i < 4; ++i)
    {
        auto const request = PendingTalk.Pop(Clock::now());
        if (!request)
            return;
        Player* sender = ObjectAccessor::FindPlayer(request->sender);
        Player* bot = ObjectAccessor::FindPlayer(request->bot);
        if (!CanTalk(sender, bot, request->group) || sender->GetSession()->GetAccountId() != request->account)
            continue;
        ChatHandler(sender->GetSession()).PSendSysMessage("Legends (%s): %s",
            bot->GetName().c_str(), Conversation::Reply(request->topic));
    }
}

class LegendsOrderLifecycle : public PlayerScript
{
public:
    LegendsOrderLifecycle() : PlayerScript("LegendsOrderLifecycle") { }

    void OnLogout(Player* player) override
    {
        ObjectGuid const guid = player->GetGUID();
        DungeonClear.Logout(*player);
        PendingTalk.Cancel(guid);
        PendingOrders.erase(std::remove_if(PendingOrders.begin(), PendingOrders.end(),
            [guid](ChatOrder const& item) { return item.sender == guid || item.bot == guid; }), PendingOrders.end());
    }
};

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

LegendsBots::Sage::RealmFacts SageFacts;

class LegendsBotsWorld : public WorldScript
{
public:
    LegendsBotsWorld() : WorldScript("LegendsBotsWorld") { }

    void OnConfigLoad(bool /*reload*/) override
    {
        ModuleConfig::Load("mod_legends_bots");
        std::lock_guard<std::mutex> lock(IntakeMutex);
        bool const moduleEnabled = sConfigMgr->GetBoolDefault("LegendsBots.Enable", false);
        Companion.Configure(moduleEnabled);
        CompanionTalk.Configure(moduleEnabled);
        DungeonClear.Configure(moduleEnabled);
        bool const sageEnabled = moduleEnabled && sConfigMgr->GetBoolDefault("LegendsBots.Sage", false);
        SageFacts.Configure(sageEnabled);
        TC_LOG_INFO("server.loading", "mod_legends_bots: Sage %s", sageEnabled ? "enabled" : "disabled");
        Enabled = moduleEnabled && sConfigMgr->GetBoolDefault("LegendsBots.Recruit", false);
        OrdersEnabled = moduleEnabled && sConfigMgr->GetBoolDefault("LegendsBots.ChatOrders", false);
        PendingOrders.clear();
        ConversationEnabled = moduleEnabled && sConfigMgr->GetBoolDefault("LegendsBots.Conversation", false);
        PendingTalk.Clear();
        TC_LOG_INFO("server.loading", "mod_legends_bots: local conversation %s", ConversationEnabled ? "enabled" : "disabled");
        ChatAliasEnabled = Enabled && sConfigMgr->GetBoolDefault("LegendsBots.ChatAlias", false);
        if (!Enabled)
        {
            Pending.clear();
            Cooldowns.clear();
        }
        TC_LOG_INFO("server.loading", "mod_legends_bots: recruitment %s, $lfg say/party alias %s",
            Enabled ? "enabled" : "disabled", ChatAliasEnabled ? "enabled" : "disabled");
        TC_LOG_INFO("server.loading", "mod_legends_bots: deterministic chat orders %s",
            OrdersEnabled ? "enabled" : "disabled");
    }

    void OnStartup() override
    {
        SageFacts.Refresh();
        Companion.Startup();
        CompanionTalk.Startup();
    }
    void OnShutdown() override { PendingTalk.Clear(); }

    void OnUpdate(uint32 /*diff*/) override
    {
        SageFacts.Refresh();
        DrainChatOrders();
        DrainTalk();
        Companion.Update();
        CompanionTalk.Update();
        DungeonClear.Update();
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
        static std::vector<ChatCommand> sage = {
            { "item", &HandleSage<LegendsBots::Sage::Kind::Item>, rbac::RBAC_PERM_COMMAND_COMMANDS, Trinity::ChatCommands::Console::No },
            { "quest", &HandleSage<LegendsBots::Sage::Kind::Quest>, rbac::RBAC_PERM_COMMAND_COMMANDS, Trinity::ChatCommands::Console::No },
            { "npc", &HandleSage<LegendsBots::Sage::Kind::Npc>, rbac::RBAC_PERM_COMMAND_COMMANDS, Trinity::ChatCommands::Console::No },
        };
        static std::vector<ChatCommand> subcommands = {
            { "recruit", &HandleRecruit, rbac::RBAC_PERM_COMMAND_COMMANDS, Trinity::ChatCommands::Console::No },
            { "sage", sage, rbac::RBAC_PERM_COMMAND_COMMANDS, Trinity::ChatCommands::Console::No },
            { "companion", &HandleCompanion, rbac::RBAC_PERM_COMMAND_COMMANDS, Trinity::ChatCommands::Console::No },
            { "dungeon", &HandleDungeon, rbac::RBAC_PERM_COMMAND_COMMANDS, Trinity::ChatCommands::Console::No },
        };
        return {{ "legends", subcommands, rbac::RBAC_PERM_COMMAND_COMMANDS, Trinity::ChatCommands::Console::No }};
    }

    template<LegendsBots::Sage::Kind kind>
    static bool HandleSage(ChatHandler* handler, char const* args)
    {
        return SageFacts.Reply(*handler, kind, args);
    }

    static bool HandleCompanion(ChatHandler* handler, char const* args)
    {
        return Companion.Command(*handler, args ? args : "");
    }

    static bool HandleDungeon(ChatHandler* handler, char const* args)
    {
        return DungeonClear.Command(*handler, args ? args : "");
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

bool ClaimCompanionTalk(Player* speaker, Player* bot, uint32_t type, std::string const& text)
{
    return CompanionTalk.Claim(speaker, bot, type, text);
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
    new LegendsBotsWorld();
    new LegendsRecruitmentCommands();
    new LegendsOrderLifecycle();
    new LegendsBots::Companion::Events(Companion);
    new LegendsBots::Companion::ChatEvents(CompanionTalk);
    new LegendsBots::Companion::ChatGroupEvents(CompanionTalk);
    ChatTextHandlers::Conversation::Register(&ClaimCompanionTalk);
    ChatTextHandlers::Register(&MatchRecruitmentChat);
    ChatTextHandlers::Directed::Register(&MatchChatOrder);
    ChatTextHandlers::Directed::Register(&MatchTalk);
}
