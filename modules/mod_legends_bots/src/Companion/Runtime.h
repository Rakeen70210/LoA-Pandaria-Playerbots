#ifndef LOA_LEGENDS_COMPANION_RUNTIME_H
#define LOA_LEGENDS_COMPANION_RUNTIME_H

#include "../Guide/Runtime.h"
#include "Roles.h"
#include "Upkeep.h"

#include "AccountMgr.h"
#include "BotFactory.h"
#include "CharacterCache.h"
#include "Chat.h"
#include "Config.h"
#include "Creature.h"
#include "DatabaseEnv.h"
#include "DBCStores.h"
#include "GameTime.h"
#include "Group.h"
#include "Item.h"
#include "Log.h"
#include "ModuleContent.h"
#include "ObjectAccessor.h"
#include "Opcodes.h"
#include "PlayerbotAIConfig.h"
#include "PlayerbotRepository.h"
#include "Playerbots.h"
#include "ScriptMgr.h"
#include "ServiceBotAccount.h"
#include "World.h"
#include "WorldPacket.h"
#include "WorldSession.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <mutex>
#include <set>
#include <optional>
#include <string_view>
#include <vector>

namespace LegendsBots::Companion
{
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

struct Binding
{
    ObjectGuid bot;
    uint64 generation;
    uint64 epoch;
};

struct Request
{
    Binding binding;
    uint64 token;
    Clock::time_point expires;
};

struct Milestone
{
    Binding binding;
    uint32 owner;
    unsigned kind;
    uint32 subject;
    uint64 actor;
    uint64 occurrence;
};

// An active (summoned) companion: its owner and binding.
struct Pair
{
    ObjectGuid owner;
    Binding binding;
};

class Runtime
{
public:
    // World-thread methods except Record. Map hooks only enqueue small typed
    // values; they never query the DB or retain pointers to game objects.
    void Configure(bool enabled)
    {
        Enabled = enabled && sConfigMgr->GetBoolDefault("LegendsBots.Companion", false);
        GuideEnabled = Enabled && sConfigMgr->GetBoolDefault("LegendsBots.Guide", false);
        CatchUpEnabled = Enabled && sConfigMgr->GetBoolDefault("LegendsBots.CompanionCatchUp", false);
        UpkeepEnabled = Enabled && sConfigMgr->GetBoolDefault("LegendsBots.CompanionUpkeep", false);
        RolesEnabled = Enabled && sConfigMgr->GetBoolDefault("LegendsBots.CompanionRoles", false);
        bool const memory = Enabled && sConfigMgr->GetBoolDefault("LegendsBots.CompanionMemory", false);
        std::lock_guard<std::mutex> lock(EventsMutex);
        RecordMemory = memory && HaveMemory;
        if (!RecordMemory)
            Events.clear();
        if (!Enabled)
            Pending.clear();
    }

    void Startup()
    {
        auto tables = CharacterDatabase.Query("SELECT COUNT(*) FROM information_schema.tables WHERE table_schema=DATABASE() "
            "AND table_name IN ('legends_companion_binding','legends_companion_pool')");
        auto trigger = CharacterDatabase.Query("SELECT COUNT(*) FROM information_schema.triggers WHERE trigger_schema=DATABASE() "
            "AND trigger_name='legends_companion_owner_soft_delete'");
        HaveStorage = Installed("Companion") &&
            tables && tables->Fetch()[0].GetUInt64() == 2 && trigger && trigger->Fetch()[0].GetUInt64() == 1;
        auto history = CharacterDatabase.Query("SELECT COUNT(*) FROM information_schema.tables WHERE table_schema=DATABASE() "
            "AND table_name='legends_companion_milestone'");
        HaveMemory = HaveStorage && Installed("CompanionMemory") &&
            history && history->Fetch()[0].GetUInt64() == 1;
        auto roles = CharacterDatabase.Query("SELECT COUNT(*) FROM information_schema.tables WHERE table_schema=DATABASE() "
            "AND table_name='legends_companion_role'");
        HaveRoles = HaveStorage && Installed("CompanionRole") && roles && roles->Fetch()[0].GetUInt64() == 1;
        auto chat = CharacterDatabase.Query("SELECT COUNT(*) FROM information_schema.tables WHERE table_schema=DATABASE() "
            "AND table_name IN ('legends_companion_chat','legends_companion_persona','legends_companion_journal',"
            "'legends_companion_seen','legends_companion_chat_line','legends_companion_chat_summary',"
            "'legends_companion_lookup')");
        // The tables stay when the storage switch is turned off (no-op uninstall), and their rows
        // still hold the binding epoch in place, so `forget` clears them whenever they exist.
        ChatTables = HaveStorage && chat && chat->Fetch()[0].GetUInt64() == 7;
        HaveChatStorage = ChatTables && Installed("CompanionChat");
        {
            std::lock_guard<std::mutex> lock(EventsMutex);
            RecordMemory = Enabled && HaveMemory && sConfigMgr->GetBoolDefault("LegendsBots.CompanionMemory", false);
        }
        Reconcile();
    }

    bool Command(ChatHandler& chat, std::string_view verb)
    {
        Player* owner = chat.GetSession()->GetPlayer();
        if (!Enabled || !sPlayerbotAIConfig->enabled || !HaveStorage || !owner ||
            owner->GetSession()->IsBot() || GET_PLAYERBOT_AI(owner))
            return Reply(chat, "Legends companions are unavailable.");

        if (verb == "guide" || verb.substr(0, 6) == "guide ")
            return GuideCommand(chat, *owner, verb.size() > 6 ? verb.substr(6) : std::string_view{});

        // Class and role choice (Roles.h) only when LegendsBots.CompanionRoles is on;
        // otherwise the commands are exactly the plain ones.
        bool const bindChoice = RolesEnabled && verb.substr(0, 5) == "bind ";
        bool const roleVerb = RolesEnabled && (verb == "role" || verb.substr(0, 5) == "role ");
        if (verb != "bind" && !bindChoice && !roleVerb && verb != "status" && verb != "summon" && verb != "dismiss" &&
            verb != "release" && verb != "release confirm" && verb != "memory" &&
            verb != "forget" && verb != "forget confirm")
            return Reply(chat, RolesEnabled ?
                "Usage: .legends companion bind [class] [tank|healer|damage]|status|summon|dismiss|role|release|memory|forget" :
                "Usage: .legends companion bind|status|summon|dismiss|release|memory|forget");

        ObjectGuid const guid = owner->GetGUID();
        auto const now = Clock::now();
        if (Cooldowns.count(guid) || Cooldowns.size() >= 128)
            return Reply(chat, "Please wait before using another companion command.");
        Cooldowns.emplace(guid, now + 1s);
        auto binding = Find(*owner);
        if (verb == "bind" || bindChoice)
        {
            if (binding)
                return Reply(chat, "This character already has a bound companion.");
            if (!PlayerbotHolder::CanStartServiceBot(*owner))
                return Reply(chat, "Bind outdoors, out of combat, solo or leading a normal party with space.");
            Roles::Choice choice;
            if (bindChoice)
            {
                choice = Roles::Parse(verb.substr(5));
                if (!choice.ok)
                    return Reply(chat, "Usage: .legends companion bind [class] [tank|healer|damage]");
                if (choice.role != Roles::Role::Any && !HaveRoles)
                    return Reply(chat, "Choosing a companion role is unavailable.");
                if (choice.cls && !Roles::CanFill(Specs(choice.cls), choice.role))
                {
                    chat.PSendSysMessage("A %s cannot be a %s.", Roles::ClassName(choice.cls), Roles::RoleName(choice.role));
                    return true;
                }
            }
            return Bind(chat, *owner, choice);
        }
        if (!binding)
            return Reply(chat, "No companion is bound to this character.");
        if (verb == "status")
        {
            std::string name;
            if (!sCharacterCache->GetCharacterNameByGuid(binding->bot, name))
                return Reply(chat, "Your bound companion is unavailable.");
            Player* bot = Managed(*owner, binding->bot);
            chat.PSendSysMessage("Companion: %s (%s).", name.c_str(), bot ? "active" :
                Pending.count(guid) ? "summoning" : "dismissed");
            if (RolesEnabled)
                Describe(chat, *binding, bot);
            return true;
        }
        if (roleVerb)
            return RoleCommand(chat, *owner, *binding, verb.size() > 5 ? verb.substr(5) : std::string_view{});
        if (verb == "summon")
            return Summon(chat, *owner, *binding);
        if (verb == "dismiss" || verb == "release confirm")
        {
            if (owner->IsInCombat())
                return Reply(chat, "Companions cannot be dismissed or released during combat.");
            if (Player* bot = Managed(*owner, binding->bot); bot && bot->IsInCombat())
                return Reply(chat, "Your companion is in combat.");
            Pending.erase(guid);
            Stop(*owner, binding->bot);
            if (verb == "dismiss")
                return Reply(chat, "Companion dismissed. Your binding remains.");
            if (ObjectAccessor::FindConnectedPlayer(binding->bot))
                return Reply(chat, "Companion is still online; release refused.");
            CharacterDatabase.DirectPExecute("DELETE FROM legends_companion_binding WHERE owner_guid=%u AND generation=" UI64FMTD,
                guid.GetCounter(), binding->generation);
            auto result = CharacterDatabase.PQuery("SELECT EXISTS(SELECT 1 FROM legends_companion_binding WHERE owner_guid=%u)", guid.GetCounter());
            return Reply(chat, result && !result->Fetch()[0].GetUInt8() ?
                "Companion released and its shared history erased." : "Release could not be confirmed.");
        }
        if (verb == "release")
            return Reply(chat, "Release ends ownership and erases the shared history. Type .legends companion release confirm to proceed.");
        if (!RecordMemory)
            return Reply(chat, "Companion memory is unavailable.");
        if (verb == "memory")
            return Recall(chat, *owner, *binding);
        if (verb == "forget")
            return Reply(chat, "Type .legends companion forget confirm to erase the shared history.");
        return Forget(chat, *owner, *binding);
    }

    void Update()
    {
        auto const now = Clock::now();
        if (now >= NextSweep)
        {
            for (auto it = Cooldowns.begin(); it != Cooldowns.end(); )
                it = it->second <= now ? Cooldowns.erase(it) : std::next(it);
            for (auto it = Pending.begin(); it != Pending.end(); )
                it = it->second.expires <= now ? Pending.erase(it) : std::next(it);
            UpdateGuides(now);
            Maintain();
            NextSweep = now + 1s;
        }
        // Active is modified only on the world thread; the lock publishes a
        // snapshot of the active bindings to map-thread event collectors.
        std::vector<std::pair<ObjectGuid, Binding>> stopping;
        for (auto const& [guid, binding] : Active)
        {
            Player* owner = ObjectAccessor::FindConnectedPlayer(guid);
            Player* bot = owner ? Managed(*owner, binding.bot) : nullptr;
            if (!Enabled || !sPlayerbotAIConfig->enabled || !bot || !owner->GetOriginalGroup() ||
                owner->GetOriginalGroup() != bot->GetOriginalGroup() ||
                !IsNormalParty(owner->GetOriginalGroup()))
                stopping.emplace_back(guid, binding);
        }
        for (auto const& [guid, binding] : stopping)
        {
            if (Player* owner = ObjectAccessor::FindConnectedPlayer(guid))
                Stop(*owner, binding.bot);
            else
                RemoveActive(guid);
        }
        DrainEvents();
        if (now >= NextReconcile)
            Reconcile();
    }

    void Logout(Player& player)
    {
        Pending.erase(player.GetGUID());
        RemoveActive(player.GetGUID()); // Playerbots owns the logout path for its bots.
    }

    void Record(Player& participant, unsigned kind, uint32 subject, ObjectGuid actor)
    {
        Group* group = participant.GetGroup();
        if (!group || !participant.IsInWorld() || !IsNormalParty(group))
            return;
        std::lock_guard<std::mutex> lock(EventsMutex);
        if (!RecordMemory || Events.size() >= 64)
            return;
        // A catch-up raise is not a level-up the pair lived through together.
        if (kind == 1 && participant.GetGUID() == Raising)
            return;
        for (GroupReference* reference = group->GetFirstMember(); reference; reference = reference->next())
        {
            Player* owner = reference->GetSource();
            if (!owner)
                continue;
            auto it = Active.find(owner->GetGUID());
            if (it == Active.end())
                continue;
            Binding const& binding = it->second;
            ObjectGuid const participantGuid = participant.GetGUID();
            if (participantGuid != it->first && participantGuid != binding.bot)
                continue;
            Player* bot = ObjectAccessor::FindConnectedPlayer(binding.bot);
            if (!bot || !bot->IsInWorld() || !owner->IsInWorld() || bot->GetGroup() != group ||
                owner->GetGroup() != group || !owner->IsInMap(bot) || !owner->IsWithinDistInMap(bot, 60.0f))
                return;
            uint64 const occurrence = kind == 1 ? subject :
                (uint64(GameTime::GetGameTime()) << 32) | GameTime::GetGameTimeMS();
            Events.push_back({binding, it->first.GetCounter(), kind, subject, actor.GetRawValue(), occurrence});
            return;
        }
    }

    // The active pair `guid` belongs to, as owner or companion. Any thread.
    std::optional<Pair> Pairing(ObjectGuid guid)
    {
        std::lock_guard<std::mutex> lock(EventsMutex);
        if (auto it = Active.find(guid); it != Active.end())
            return Pair{it->first, it->second};
        for (auto const& [owner, binding] : Active)
            if (binding.bot == guid)
                return Pair{owner, binding};
        return {};
    }

    std::vector<Pair> Pairs()
    {
        std::lock_guard<std::mutex> lock(EventsMutex);
        std::vector<Pair> pairs;
        pairs.reserve(Active.size());
        for (auto const& [owner, binding] : Active)
            pairs.push_back({owner, binding});
        return pairs;
    }

    // A catch-up raise is not a level-up the pair lived through together. Any thread.
    bool IsRaising(ObjectGuid guid)
    {
        std::lock_guard<std::mutex> lock(EventsMutex);
        return guid == Raising;
    }

    // A Guide walk is on for this owner. World thread.
    bool Guiding(ObjectGuid owner) const { return Guides.count(owner) != 0; }

    // The companion chat tables (CompanionChat migration) are installed.
    bool HaveChat() const { return HaveChatStorage; }

    // The binding's chosen role while summoned. World thread.
    Roles::Role ChosenRole(ObjectGuid owner) const
    {
        auto it = Cares.find(owner);
        return it == Cares.end() ? Roles::Role::Any : it->second.role;
    }

    static Player* Managed(Player& owner, ObjectGuid bot)
    {
        auto* manager = GET_PLAYERBOT_MGR(&owner);
        return manager ? manager->GetPlayerBot(bot) : nullptr;
    }

    // Alive, out of combat, not travelling: a companion may change its talents or gear.
    static bool Ready(Player& player) { return Settled(player); }

    static std::vector<Roles::Spec> ClassSpecs(uint8 cls) { return Specs(cls); }

    // Chat action (Act.h): the owner asked the summoned companion to play talent tab `tab`. Talents and
    // glyphs are picked again for it; a chosen role the new specialization does not play follows it.
    // World thread. Empty when done, else why not.
    std::string SwitchSpec(Player& owner, Player& bot, Binding const& binding, unsigned tab, bool& roleChanged)
    {
        roleChanged = false;
        Roles::Role specRole = Roles::Role::Any;
        for (auto const& spec : Specs(bot.GetClass()))
            if (spec.tab == tab)
                specRole = spec.role;
        if (specRole == Roles::Role::Any)
            return "That is not one of your specializations.";
        Roles::Role role = LoadRole(binding.generation);
        if (role != Roles::Role::Any && role != specRole)
        {
            if (!SaveRole(owner, binding.generation, specRole))
                return "Your role could not be changed to match.";
            role = specRole;
            roleChanged = true;
        }
        if (auto care = Cares.find(owner.GetGUID()); care != Cares.end())
        {
            care->second.role = role;
            care->second.roleTried = Roles::Role::Any;
        }
        uint32 const before = uint32(bot.GetSpecialization());
        if (bot.GetSpecialization() != SPEC_NONE)
            bot.ResetTalents(true, true, true);
        WorldPacket packet(CMSG_SET_PRIMARY_TALENT_TREE);
        packet << uint32(tab);
        bot.GetSession()->HandeSetTalentSpecialization(packet);
        bot.ActivateSpec(0);
        BotFactory factory(&bot, bot.GetLevel());
        Learn(bot, factory, role, true);
        bot.SaveToDB(false);
        uint32 const after = uint32(bot.GetSpecialization());
        TC_LOG_INFO("server.legends", "Companion %s (%u) asked in chat by owner %u: spec %u->%u (tab %u)%s.", bot.GetName().c_str(),
            bot.GetGUID().GetCounter(), owner.GetGUID().GetCounter(), before, after, tab, roleChanged ? ", role follows" : "");
        ChrSpecializationEntry const* now = after ? sChrSpecializationStore.LookupEntry(after) : nullptr;
        return now && now->TabPage == tab ? "" : "The change did not take.";
    }

private:
    static bool Installed(std::string_view feature)
    {
        for (auto const& status : ModuleContent::GetStatus())
            if (status.Feature->Module == "mod_legends_bots" && status.Feature->Name == feature)
                return status.Enabled && status.Applied;
        return false;
    }

    static bool Reply(ChatHandler& chat, char const* message)
    {
        chat.SendSysMessage(message);
        return true;
    }

    static bool IsNormalParty(Group const* group)
    {
        return group && !group->isRaidGroup() && !group->isBGGroup() && !group->isBFGroup() && !group->isLFGGroup();
    }

    static std::optional<Binding> Find(Player& owner)
    {
        auto result = CharacterDatabase.PQuery("SELECT b.bot_guid,b.generation,b.memory_epoch FROM legends_companion_binding b "
            "JOIN characters c ON c.guid=b.owner_guid WHERE b.owner_guid=%u AND c.account=%u AND c.deleteDate IS NULL",
            owner.GetGUID().GetCounter(), owner.GetSession()->GetAccountId());
        if (!result)
            return {};
        Field* fields = result->Fetch();
        return Binding{ObjectGuid(HighGuid::Player, fields[0].GetUInt32()), fields[1].GetUInt64(), fields[2].GetUInt64()};
    }

    bool Bind(ChatHandler& chat, Player& owner, Roles::Choice const& choice)
    {
        // Visit the full pool in random order. Filtering faction and service-account
        // eligibility below makes the first eligible bot a random draw, without a
        // pre-filter limit that could hide eligible bots on a large mixed roster.
        // Unique indexes settle concurrent claims; a lost claim tries the next bot.
        // A class or role choice only narrows the same draw.
        bool const chosen = choice.cls || choice.role != Roles::Role::Any;
        std::set<uint8> free; // eligible classes, named when the choice finds none
        auto pool = CharacterDatabase.Query("SELECT c.guid,c.account,c.race,c.class FROM legends_companion_pool p "
            "JOIN characters c ON c.guid=p.bot_guid LEFT JOIN legends_companion_binding b ON b.bot_guid=p.bot_guid "
            "WHERE b.bot_guid IS NULL AND c.account<>0 AND c.deleteDate IS NULL AND c.online=0 ORDER BY RAND()");
        if (pool)
        {
            do
            {
                Field* fields = pool->Fetch();
                uint32 const bot = fields[0].GetUInt32();
                uint8 const cls = fields[3].GetUInt8();
                std::string account;
                if (Player::TeamForRace(fields[2].GetUInt8()) != owner.GetTeam() ||
                    !AccountMgr::GetName(fields[1].GetUInt32(), account) || !ServiceBotAccount::IsReserved(account) ||
                    ObjectAccessor::FindConnectedPlayer(ObjectGuid(HighGuid::Player, bot)))
                    continue;
                free.insert(cls);
                if (chosen && ((choice.cls && cls != choice.cls) || !Roles::CanFill(Specs(cls), choice.role)))
                    continue;
                CharacterDatabase.DirectPExecute("INSERT IGNORE INTO legends_companion_binding(owner_guid,bot_guid) "
                    "SELECT o.guid,p.bot_guid FROM legends_companion_pool p JOIN characters c ON c.guid=p.bot_guid "
                    "JOIN characters o ON o.guid=%u WHERE o.account=%u AND o.deleteDate IS NULL AND p.bot_guid=%u "
                    "AND c.account=%u AND c.deleteDate IS NULL AND c.online=0",
                    owner.GetGUID().GetCounter(), owner.GetSession()->GetAccountId(), bot, fields[1].GetUInt32());
                auto const bound = Find(owner);
                if (!bound)
                    continue;
                if (!chosen)
                    return Reply(chat, "Companion bound. Use .legends companion status or summon.");
                std::string name;
                sCharacterCache->GetCharacterNameByGuid(bound->bot, name);
                if (choice.role != Roles::Role::Any && !SaveRole(owner, bound->generation, choice.role))
                {
                    chat.PSendSysMessage("Companion bound: %s, %s. Its role could not be saved; use .legends companion role.",
                        name.c_str(), Roles::ClassName(cls));
                    return true;
                }
                chat.PSendSysMessage("Companion bound: %s, %s, role %s. Use .legends companion status or summon.",
                    name.c_str(), Roles::ClassName(cls), Roles::RoleName(choice.role));
                return true;
            } while (pool->NextRow());
        }
        if (!chosen)
            return Reply(chat, "No eligible companion could be claimed.");
        std::string wanted = choice.cls ? Roles::ClassName(choice.cls) : "";
        if (choice.role != Roles::Role::Any)
            wanted += std::string(wanted.empty() ? "" : " ") + Roles::RoleName(choice.role);
        std::string available;
        for (uint8 cls : free)
            available += std::string(available.empty() ? "" : ", ") + Roles::ClassName(cls);
        chat.PSendSysMessage("No free %s companion for your faction. Free now: %s.", wanted.c_str(),
            available.empty() ? "none" : available.c_str());
        return true;
    }

    // The class's specializations with their roles and AiPlayerbot.RandomClassSpecProb weights.
    static std::vector<Roles::Spec> Specs(uint8 cls)
    {
        std::vector<Roles::Spec> specs;
        if (cls >= MAX_CLASSES)
            return specs;
        for (uint32 i = 0; i < sChrSpecializationStore.GetNumRows(); ++i)
        {
            ChrSpecializationEntry const* spec = sChrSpecializationStore.LookupEntry(i);
            if (spec && spec->classId == cls && spec->TabPage < PlayerbotAIConfig::MAX_SPECNO)
                specs.push_back({spec->TabPage, Roles::Role(Player::GetRoleForGroup(spec->Id)),
                    sPlayerbotAIConfig->randomClassSpecProb[cls][spec->TabPage]});
        }
        return specs;
    }

    static char const* SpecName(uint32 specId)
    {
        ChrSpecializationEntry const* spec = specId ? sChrSpecializationStore.LookupEntry(specId) : nullptr;
        return spec && spec->Name && *spec->Name ? spec->Name : "no specialization";
    }

    Roles::Role LoadRole(uint64 generation) const
    {
        if (!HaveRoles)
            return Roles::Role::Any;
        auto result = CharacterDatabase.PQuery("SELECT role FROM legends_companion_role WHERE generation=" UI64FMTD, generation);
        uint8 const role = result ? result->Fetch()[0].GetUInt8() : 0;
        return role <= uint8(Roles::Role::Tank) ? Roles::Role(role) : Roles::Role::Any;
    }

    // Any removes the row. The binding must still be the owner's.
    bool SaveRole(Player& owner, uint64 generation, Roles::Role role)
    {
        if (role == Roles::Role::Any)
            CharacterDatabase.DirectPExecute("DELETE FROM legends_companion_role WHERE generation=" UI64FMTD, generation);
        else
            CharacterDatabase.DirectPExecute("INSERT INTO legends_companion_role(generation,role) SELECT generation,%u "
                "FROM legends_companion_binding WHERE generation=" UI64FMTD " AND owner_guid=%u ON DUPLICATE KEY UPDATE role=%u",
                uint32(role), generation, owner.GetGUID().GetCounter(), uint32(role));
        return LoadRole(generation) == role;
    }

    void Describe(ChatHandler& chat, Binding const& binding, Player* bot) const
    {
        CharacterCacheEntry const* entry = sCharacterCache->GetCharacterCacheByGuid(binding.bot);
        if (!entry)
            return;
        auto const role = Roles::RoleName(LoadRole(binding.generation));
        if (bot)
            chat.PSendSysMessage("Level %u %s, %s, role %s.", uint32(bot->GetLevel()), Roles::ClassName(entry->Class),
                SpecName(uint32(bot->GetSpecialization())), role);
        else
            chat.PSendSysMessage("Level %u %s, role %s.", StoredLevel(binding.bot, entry->Level), Roles::ClassName(entry->Class),
                role);
    }

    // The character cache does not follow level changes; read an offline companion's saved level.
    static uint32 StoredLevel(ObjectGuid bot, uint32 fallback)
    {
        auto result = CharacterDatabase.PQuery("SELECT level FROM characters WHERE guid=%u", bot.GetCounter());
        return result ? uint32(result->Fetch()[0].GetUInt8()) : fallback;
    }

    bool RoleCommand(ChatHandler& chat, Player& owner, Binding const& binding, std::string_view text)
    {
        if (!HaveRoles)
            return Reply(chat, "Choosing a companion role is unavailable.");
        CharacterCacheEntry const* entry = sCharacterCache->GetCharacterCacheByGuid(binding.bot);
        if (!entry)
            return Reply(chat, "Your bound companion is unavailable.");
        std::string word(text);
        word.erase(0, word.find_first_not_of(' '));
        word.erase(word.find_last_not_of(' ') + 1);
        std::transform(word.begin(), word.end(), word.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (word.empty())
        {
            chat.PSendSysMessage("Companion role: %s. Use .legends companion role tank|healer|damage|any.",
                Roles::RoleName(LoadRole(binding.generation)));
            return true;
        }
        Roles::Role role;
        if (!Roles::ParseRole(word, role))
            return Reply(chat, "Usage: .legends companion role tank|healer|damage|any");
        if (!Roles::CanFill(Specs(entry->Class), role))
        {
            chat.PSendSysMessage("A %s cannot be a %s.", Roles::ClassName(entry->Class), Roles::RoleName(role));
            return true;
        }
        if (!SaveRole(owner, binding.generation, role))
            return Reply(chat, "The companion role could not be saved.");
        if (auto care = Cares.find(owner.GetGUID()); care != Cares.end())
        {
            care->second.role = role;
            care->second.roleTried = Roles::Role::Any;
        }
        Player* bot = Managed(owner, binding.bot);
        uint32 const level = bot ? bot->GetLevel() : StoredLevel(binding.bot, entry->Level);
        if (role == Roles::Role::Any)
            return Reply(chat, "Companion role cleared. It keeps its current specialization.");
        if (level < Roles::SpecLevel)
            chat.PSendSysMessage("Companion role set to %s. It takes it up at level %u.", Roles::RoleName(role), Roles::SpecLevel);
        else if (bot && Roles::Role(Player::GetRoleForGroup(uint32(bot->GetSpecialization()))) == role)
            chat.PSendSysMessage("Companion role set to %s. Its specialization already plays it.", Roles::RoleName(role));
        else if (bot)
            chat.PSendSysMessage("Companion role set to %s. It switches once you are both out of combat.", Roles::RoleName(role));
        else
            chat.PSendSysMessage("Companion role set to %s. It switches when summoned, once you are both out of combat.",
                Roles::RoleName(role));
        return true;
    }

    bool Summon(ChatHandler& chat, Player& owner, Binding binding)
    {
        ObjectGuid const guid = owner.GetGUID();
        if (Managed(owner, binding.bot))
            return Reply(chat, "Your companion is already active.");
        if (Pending.count(guid) || Pending.size() >= 16)
            return Reply(chat, "A summon is pending or the service is busy.");
        auto* manager = GET_PLAYERBOT_MGR(&owner);
        uint64 const token = ++NextToken;
        Pending.emplace(guid, Request{binding, token, Clock::now() + 10s});
        bool const queued = manager && manager->QueueServiceBot(binding.bot, owner,
            [this, guid, token](Player& current, bool completed)
        {
            auto it = Pending.find(guid);
            if (!Enabled || current.GetGUID() != guid || it == Pending.end() || it->second.token != token)
                return false;
            Request const request = it->second;
            auto rechecked = Find(current);
            bool const valid = Clock::now() < request.expires && rechecked &&
                rechecked->generation == request.binding.generation && rechecked->bot == request.binding.bot;
            if (completed)
            {
                Pending.erase(it);
                if (valid)
                {
                    Care care;
                    care.role = LoadRole(rechecked->generation);
                    Cares.insert_or_assign(guid, care);
                    std::lock_guard<std::mutex> lock(EventsMutex);
                    Active.insert_or_assign(guid, *rechecked);
                }
            }
            return valid;
        });
        if (!queued)
        {
            Pending.erase(guid);
            return Reply(chat, "Summon refused. Be outdoors, out of combat and queues, solo or leading a normal party with space.");
        }
        return Reply(chat, "Companion summon requested.");
    }

    bool GuideCommand(ChatHandler& chat, Player& owner, std::string_view verb)
    {
        using Decision = Guide::Progress::Decision;
        auto const guid = owner.GetGUID();
        auto it = Guides.find(guid);
        if (verb == "stop")
            return Reply(chat, EndGuide(guid) ? "Guide stopped." : "No guide is active.");
        if (!GuideEnabled)
            return Reply(chat, "Legends Guide is unavailable.");
        if (verb == "status")
            return Reply(chat, it == Guides.end() ? "No guide is active." :
                it->second.Last == Decision::WaitForCombat ? "Guide waiting for combat to end." :
                it->second.Last == Decision::WaitForOwner ? "Guide waiting for you to catch up." :
                "Guiding to the Lion's Pride Inn.");
        if (verb != "lion's pride inn" && verb != "lions pride inn")
            return Reply(chat, "Usage: .legends companion guide lions pride inn|status|stop");
        if (it != Guides.end() || Guides.size() >= 4)
            return Reply(chat, "Guide is already active or at capacity.");
        auto binding = Active.find(guid);
        Player* bot = binding == Active.end() ? nullptr : Managed(owner, binding->second.bot);
        if (!bot || !IsNormalParty(owner.GetGroup()) || owner.IsInCombat() || bot->IsInCombat() ||
            !Guide::Grounded(owner) || !Guide::Grounded(*bot) || owner.GetMap() != bot->GetMap() ||
            owner.GetDistance(bot) > 15.0f)
            return Reply(chat, "Start out of combat near your summoned companion while leading a normal party on foot.");
        Creature* destination = Guide::FindDestination(owner);
        if (!destination)
            return Reply(chat, "The guide pilot only covers the Lion's Pride Inn from nearby in Goldshire.");
        auto now = Clock::now();
        Guide::Session session(owner, *bot, *destination, binding->second.generation, now);
        if (!session.Authorized(owner, *bot))
            return Reply(chat, "This party cannot start Guide here.");
        auto* ai = GET_PLAYERBOT_AI(bot);
        if (!ai || ai->GetMaster() != &owner)
            return Reply(chat, "The companion is no longer under your control.");
        session.RestoreFollow = ai->HasStrategy("follow", BOT_STATE_NON_COMBAT);
        Guides.emplace(guid, std::move(session));
        if (Guides.at(guid).RestoreFollow)
            ai->ChangeStrategy("-follow", BOT_STATE_NON_COMBAT);
        return Reply(chat, "Guide started. Follow your companion to the Lion's Pride Inn.");
    }

    bool EndGuide(ObjectGuid guid)
    {
        auto it = Guides.find(guid);
        if (it == Guides.end())
            return false;
        if (Player* owner = ObjectAccessor::FindConnectedPlayer(guid))
            if (Player* bot = Managed(*owner, it->second.Bot))
            {
                it->second.StopMovement(*bot);
                if (auto* ai = GET_PLAYERBOT_AI(bot); ai && ai->GetMaster() == owner && it->second.RestoreFollow &&
                    !ai->HasStrategy("follow", BOT_STATE_NON_COMBAT))
                    ai->ChangeStrategy("+follow", BOT_STATE_NON_COMBAT);
            }
        Guides.erase(it);
        return true;
    }

    void UpdateGuides(Clock::time_point now)
    {
        using Decision = Guide::Progress::Decision;
        for (auto it = Guides.begin(); it != Guides.end(); )
        {
            auto const guid = it->first;
            auto& session = (it++)->second;
            Player* owner = ObjectAccessor::FindConnectedPlayer(guid);
            auto const binding = Active.find(guid);
            Player* bot = owner && GuideEnabled && sPlayerbotAIConfig->enabled && binding != Active.end() &&
                binding->second.bot == session.Bot && binding->second.generation == session.Generation &&
                IsNormalParty(owner->GetGroup()) ? Managed(*owner, session.Bot) : nullptr;
            auto* ai = bot ? GET_PLAYERBOT_AI(bot) : nullptr;
            auto const decision = ai && ai->GetMaster() == owner && !ai->HasStrategy("follow", BOT_STATE_NON_COMBAT) ?
                session.Update(*owner, *bot, now) : Decision::Stop;
            if (decision == Decision::Arrived || decision == Decision::Stop)
            {
                char const* message = decision == Decision::Arrived ? "Guide arrived at the Lion's Pride Inn." : session.StopReason;
                EndGuide(guid);
                if (owner && owner->IsInWorld())
                    ChatHandler(owner->GetSession()).SendSysMessage(message);
            }
        }
    }

    // Bound-companion catch-up and talent upkeep (Upkeep.h). World thread, after
    // the map update, at most one companion per one-second sweep. Both members
    // of the pair must be settled: alive, out of combat, on the same map, not
    // travelling, and the companion still answers to its owner.
    static bool Settled(Player& player)
    {
        return player.IsInWorld() && player.IsAlive() && !player.IsInCombat() && !player.IsBeingTeleported() &&
            !player.HasUnitState(UNIT_STATE_IN_FLIGHT) && !player.GetSession()->PlayerLogout();
    }

    void Maintain()
    {
        if (!CatchUpEnabled && !UpkeepEnabled && !RolesEnabled)
            return;
        uint32 const maxLevel = sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL);
        std::vector<std::pair<ObjectGuid, ObjectGuid>> pairs;
        for (auto const& [guid, binding] : Active)
            pairs.emplace_back(guid, binding.bot);
        for (auto const& [guid, botGuid] : pairs)
        {
            Player* owner = Guides.count(guid) ? nullptr : ObjectAccessor::FindConnectedPlayer(guid);
            Player* bot = owner ? Managed(*owner, botGuid) : nullptr;
            auto* ai = bot ? GET_PLAYERBOT_AI(bot) : nullptr;
            auto care = Cares.find(guid);
            if (!ai || ai->GetMaster() != owner || care == Cares.end() || !Settled(*owner) || !Settled(*bot) ||
                !owner->IsInMap(bot))
                continue;
            Roles::Role const role = RolesEnabled ? care->second.role : Roles::Role::Any;
            Roles::Role const playing = Roles::Role(Player::GetRoleForGroup(uint32(bot->GetSpecialization())));
            Upkeep::State const state{std::min<uint32>(owner->GetLevel(), maxLevel), bot->GetLevel(),
                care->second.maintained, care->second.attempted,
                Roles::NeedsSpec(role, playing, bot->GetLevel()) && care->second.roleTried != role};
            switch (Upkeep::Next(CatchUpEnabled, UpkeepEnabled, state))
            {
                case Upkeep::Step::CatchUp:
                    care->second.attempted = state.owner;
                    CatchUp(*owner, *bot, state.owner, role);
                    break;
                case Upkeep::Step::Respec:
                {
                    care->second.roleTried = role;
                    uint32 const before = uint32(bot->GetSpecialization());
                    BotFactory factory(bot, bot->GetLevel());
                    Learn(*bot, factory, role);
                    uint32 const after = uint32(bot->GetSpecialization());
                    TC_LOG_INFO("server.legends", "Companion %s (%u) role %s at level %u for owner %u: spec %u->%u.",
                        bot->GetName().c_str(), botGuid.GetCounter(), Roles::RoleName(role), bot->GetLevel(),
                        guid.GetCounter(), before, after);
                    if (after != before)
                    {
                        bot->SaveToDB(false);
                        ChatHandler(owner->GetSession()).PSendSysMessage("Your companion %s now plays %s (%s).",
                            bot->GetName().c_str(), SpecName(after), Roles::RoleName(role));
                    }
                    break;
                }
                case Upkeep::Step::Upkeep:
                {
                    BotFactory factory(bot, bot->GetLevel());
                    Learn(*bot, factory, role);
                    TC_LOG_INFO("server.legends", "Companion %s (%u) upkeep at level %u for owner %u.", bot->GetName().c_str(),
                        botGuid.GetCounter(), bot->GetLevel(), guid.GetCounter());
                    break;
                }
                case Upkeep::Step::None:
                    continue;
            }
            care->second.maintained = bot->GetLevel();
            return;
        }
    }

    // Spells, talents, glyphs, riding and pet for the current level. Idempotent:
    // a chosen spec, talent tier or glyph stays. When the spec changes (first
    // pick at level 10, or a chosen role) the strategies are rebuilt for it.
    static void Learn(Player& bot, BotFactory& factory, Roles::Role role, bool switched = false)
    {
        auto const spec = bot.GetSpecialization();
        bool const respec = (ApplyRole(bot, role) && spec != SPEC_NONE) || switched;
        factory.InitTalentsTree(false);
        if (switched || bot.GetSpecialization() != spec)
            if (auto* ai = GET_PLAYERBOT_AI(&bot))
            {
                PlayerbotRepository::instance().Reset(ai);
                ai->ResetStrategies(false);
            }
        factory.InitMountSpells();
        factory.InitGlyphs(!respec); // the old specialization's glyphs go with it
        factory.InitPet();
    }

    // Pick a specialization for the chosen role when the current one (or none)
    // plays another. Talents are class-wide in 5.4.8 but the configured talent
    // and glyph picks are per specialization, so a change resets them for
    // InitTalentsTree and InitGlyphs to choose again. True when it changed.
    static bool ApplyRole(Player& bot, Roles::Role role)
    {
        auto const playing = Roles::Role(Player::GetRoleForGroup(uint32(bot.GetSpecialization())));
        if (!Roles::NeedsSpec(role, playing, bot.GetLevel()))
            return false;
        auto const specs = Specs(bot.GetClass());
        unsigned const weight = Roles::Weight(specs, role);
        int const tab = weight ? Roles::Pick(specs, role, urand(0, weight - 1)) : -1;
        if (tab < 0)
        {
            TC_LOG_INFO("server.legends", "Companion %s (%u): no %s specialization for class %u.", bot.GetName().c_str(),
                bot.GetGUID().GetCounter(), Roles::RoleName(role), uint32(bot.GetClass()));
            return false;
        }
        if (bot.GetSpecialization() != SPEC_NONE)
            bot.ResetTalents(true, true, true);
        WorldPacket packet(CMSG_SET_PRIMARY_TALENT_TREE);
        packet << uint32(tab);
        bot.GetSession()->HandeSetTalentSpecialization(packet);
        bot.ActivateSpec(0);
        return Roles::Role(Player::GetRoleForGroup(uint32(bot.GetSpecialization()))) == role;
    }

    void CatchUp(Player& owner, Player& bot, uint32 target, Roles::Role role)
    {
        uint32 const before = bot.GetLevel();
        {
            std::lock_guard<std::mutex> lock(EventsMutex);
            Raising = bot.GetGUID();
        }
        bot.GiveLevel(uint8(target)); // fires OnLevelChanged -> Record, which takes EventsMutex
        {
            std::lock_guard<std::mutex> lock(EventsMutex);
            Raising.Clear();
        }
        if (bot.GetLevel() != target)
        {
            TC_LOG_INFO("server.legends", "Companion %s (%u) catch-up to level %u did not take (level %u).",
                bot.GetName().c_str(), bot.GetGUID().GetCounter(), target, bot.GetLevel());
            return;
        }
        bot.InitTalentForLevel();
        bot.SetUInt32Value(PLAYER_FIELD_XP, 0);

        // Gear no better than the owner's own, at the quality bot autogear allows.
        uint32 gearScore = uint32(PlayerbotAI::GetMixedGearScore(&owner, true, false, 12) *
            sPlayerbotAIConfig->autoInitEquipLevelLimitRatio);
        gearScore = std::max<uint32>(gearScore, 1);
        uint32 const quality = uint32(std::clamp<int32>(sPlayerbotAIConfig->autoGearQualityLimit,
            ITEM_QUALITY_NORMAL, ITEM_QUALITY_EPIC));
        BotFactory factory(&bot, target, quality, gearScore);
        Learn(bot, factory, role);

        uint32 worn = 0;
        auto keptSlots = [&bot, target, &worn]()
        {
            uint32 mask = 0;
            worn = 0;
            for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
            {
                Item* item = bot.GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
                ItemTemplate const* proto = item ? item->GetTemplate() : nullptr;
                worn += proto ? 1 : 0;
                if (Upkeep::Keep({proto != nullptr, proto && proto->Quality == ITEM_QUALITY_HEIRLOOM,
                        proto ? uint32(proto->RequiredLevel) : 0u}, target))
                    mask |= 1u << slot;
            }
            return mask;
        };
        uint32 const kept = keptSlots();
        uint32 const wornBefore = worn;
        // InitEquipment draws candidates at random and can leave a slot without a
        // pick; a second pass gives the slots still empty or outleveled another draw.
        factory.SetKeptSlots(kept);
        factory.InitEquipment(true);
        factory.SetKeptSlots(keptSlots());
        factory.InitEquipment(true);
        uint32 const current = keptSlots();
        uint32 const wornAfter = worn;

        bot.SetFullHealth();
        bot.SetPower(POWER_MANA, bot.GetMaxPower(POWER_MANA));
        bot.SaveToDB(false);
        TC_LOG_INFO("server.legends", "Companion %s (%u) caught up %u->%u for owner %u: spec %u, worn %u->%u, kept slots 0x%x, "
            "current slots 0x%x, gear score cap %u, quality %u.", bot.GetName().c_str(), bot.GetGUID().GetCounter(), before,
            target, owner.GetGUID().GetCounter(), uint32(bot.GetSpecialization()), wornBefore, wornAfter, kept, current,
            gearScore, quality);
        ChatHandler(owner.GetSession()).PSendSysMessage("Your companion %s caught up to level %u.", bot.GetName().c_str(), target);
    }

    void RemoveActive(ObjectGuid owner)
    {
        EndGuide(owner);
        Cares.erase(owner);
        std::lock_guard<std::mutex> lock(EventsMutex);
        Active.erase(owner);
    }

    void Stop(Player& owner, ObjectGuid bot)
    {
        RemoveActive(owner.GetGUID());
        if (auto* manager = GET_PLAYERBOT_MGR(&owner))
            manager->LogoutPlayerBot(bot);
    }

    void Reconcile()
    {
        NextReconcile = Clock::now() + 30s;
        if (!HaveStorage)
            return;
        CharacterDatabase.DirectExecute("DELETE b FROM legends_companion_binding b JOIN characters o ON o.guid=b.owner_guid "
            "WHERE o.account=0 OR o.deleteDate IS NOT NULL");
        std::vector<std::pair<ObjectGuid, ObjectGuid>> invalid;
        for (auto const& [guid, binding] : Active)
            if (Player* owner = ObjectAccessor::FindConnectedPlayer(guid))
            {
                auto current = Find(*owner);
                if (!current || current->generation != binding.generation || current->bot != binding.bot)
                    invalid.emplace_back(guid, binding.bot);
            }
        for (auto const& [guid, bot] : invalid)
            if (Player* owner = ObjectAccessor::FindConnectedPlayer(guid))
                Stop(*owner, bot);
    }

    bool Forget(ChatHandler& chat, Player& owner, Binding const& binding)
    {
        auto tx = CharacterDatabase.BeginTransaction();
        tx->PAppend("DELETE FROM legends_companion_milestone WHERE generation=" UI64FMTD " AND memory_epoch=" UI64FMTD,
            binding.generation, binding.epoch);
        // Chat history hangs off the epoch too; the epoch cannot move while rows reference it.
        if (ChatTables)
            for (char const* table : {"legends_companion_chat", "legends_companion_journal", "legends_companion_seen",
                     "legends_companion_chat_line", "legends_companion_chat_summary"})
                tx->PAppend("DELETE FROM %s WHERE generation=" UI64FMTD " AND memory_epoch=" UI64FMTD, table,
                    binding.generation, binding.epoch);
        tx->PAppend("UPDATE legends_companion_binding SET memory_epoch=memory_epoch+1 WHERE owner_guid=%u AND generation=" UI64FMTD
            " AND memory_epoch=" UI64FMTD, owner.GetGUID().GetCounter(), binding.generation, binding.epoch);
        CharacterDatabase.DirectCommitTransaction(tx);
        auto current = Find(owner);
        if (!current || current->generation != binding.generation || current->epoch != binding.epoch + 1)
            return Reply(chat, "Forget could not be confirmed.");
        std::lock_guard<std::mutex> lock(EventsMutex);
        if (auto it = Active.find(owner.GetGUID()); it != Active.end() && it->second.generation == current->generation)
            it->second.epoch = current->epoch;
        return Reply(chat, "Shared companion history erased.");
    }

    static bool Recall(ChatHandler& chat, Player& owner, Binding const& binding)
    {
        auto result = CharacterDatabase.PQuery("SELECT m.kind,m.subject_id FROM legends_companion_milestone m "
            "JOIN legends_companion_binding b ON b.generation=m.generation AND b.memory_epoch=m.memory_epoch "
            "WHERE b.owner_guid=%u AND b.generation=" UI64FMTD " ORDER BY m.slot DESC LIMIT 8",
            owner.GetGUID().GetCounter(), binding.generation);
        if (!result)
            return Reply(chat, "No shared milestones to show.");
        do
        {
            Field* fields = result->Fetch();
            auto const subject = fields[1].GetUInt32();
            switch (fields[0].GetUInt8())
            {
                case 1: chat.PSendSysMessage("Shared level-up: level %u.", subject); break;
                case 2: chat.PSendSysMessage("Shared boss defeat: creature %u.", subject); break;
                case 3: chat.SendSysMessage("One of you fell while adventuring together."); break;
            }
        } while (result->NextRow());
        return true;
    }

    void DrainEvents()
    {
        std::vector<Milestone> events;
        {
            std::lock_guard<std::mutex> lock(EventsMutex);
            if (Events.empty())
                return;
            events.swap(Events);
        }
        // Older binding generations and epochs cannot write.
        for (auto const& event : events)
        {
            auto const& b = event.binding;
            CharacterDatabase.DirectPExecute("INSERT IGNORE INTO legends_companion_milestone "
                "(generation,memory_epoch,slot,kind,event_id,subject_id) "
                "SELECT b.generation,b.memory_epoch,slots.next_slot,%u,"
                "UNHEX(CONCAT(LPAD(HEX(" UI64FMTD "),16,'0'),LPAD(HEX(" UI64FMTD "),16,'0'))),%u "
                "FROM legends_companion_binding b JOIN characters o ON o.guid=b.owner_guid "
                "CROSS JOIN (SELECT COALESCE(MAX(slot)+1,0) next_slot FROM legends_companion_milestone "
                "WHERE generation=" UI64FMTD " AND memory_epoch=" UI64FMTD ") slots "
                "WHERE b.generation=" UI64FMTD " AND b.memory_epoch=" UI64FMTD " AND b.owner_guid=%u "
                "AND o.account<>0 AND o.deleteDate IS NULL AND slots.next_slot<64",
                event.kind, event.actor, event.occurrence, event.subject, b.generation, b.epoch,
                b.generation, b.epoch, event.owner);
        }
    }

    struct Care
    {
        uint32 maintained = 0;
        uint32 attempted = 0;
        Roles::Role role = Roles::Role::Any;      // the binding's chosen role, loaded at summon
        Roles::Role roleTried = Roles::Role::Any; // role this summon last tried to take up
    };

    bool Enabled = false;
    bool GuideEnabled = false;
    bool CatchUpEnabled = false;
    bool UpkeepEnabled = false;
    bool RolesEnabled = false;
    bool HaveRoles = false;
    std::map<ObjectGuid, Care> Cares; // world thread only, one entry per active summon
    ObjectGuid Raising;              // EventsMutex
    std::map<ObjectGuid, Guide::Session> Guides;
    bool HaveStorage = false;
    bool HaveMemory = false;
    bool HaveChatStorage = false;
    bool ChatTables = false;
    bool RecordMemory = false; // written by world thread with EventsMutex held
    uint64 NextToken = 0;
    Clock::time_point NextSweep{};
    Clock::time_point NextReconcile{};
    std::map<ObjectGuid, Request> Pending;
    std::map<ObjectGuid, Clock::time_point> Cooldowns;
    std::mutex EventsMutex;
    std::map<ObjectGuid, Binding> Active;
    std::vector<Milestone> Events;
};

class Events final : public PlayerScript
{
public:
    explicit Events(Runtime& runtime) : PlayerScript("LegendsCompanionEvents"), Service(runtime) { }
    void OnLogout(Player* player) override { Service.Logout(*player); }
    void OnLevelChanged(Player* player, uint8 oldLevel) override
    {
        if (player->GetLevel() > oldLevel)
            Service.Record(*player, 1, player->GetLevel(), player->GetGUID());
    }
    void OnCreatureKill(Player* player, Creature* killed) override
    {
        if (killed->IsDungeonBoss() || killed->isWorldBoss())
            Service.Record(*player, 2, killed->GetEntry(), killed->GetGUID());
    }
    void OnPlayerKilledByCreature(Creature*, Player* player) override { Service.Record(*player, 3, 0, player->GetGUID()); }
    void OnPVPKill(Player*, Player* killed) override { Service.Record(*killed, 3, 0, killed->GetGUID()); }

private:
    Runtime& Service;
};
}

#endif
