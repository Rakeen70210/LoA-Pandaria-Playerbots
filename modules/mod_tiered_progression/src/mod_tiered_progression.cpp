/*
 * mod_tiered_progression
 *
 *  - Raid locks: a raid can only be entered once every raid of the previous tier has been
 *    completed (e.g. Sunwell Plateau needs Black Temple and Mount Hyjal). Tiers are chained across
 *    expansions, so Karazhan needs the Ahn'Qiraj tier, Naxxramas needs Sunwell, and so on.
 *  - Level caps: experience stops at 60 / 70 / 80 / 85 until every raid of Classic / TBC / Wrath /
 *    Cataclysm has been completed.
 *
 * A raid counts as completed for every player inside the instance when its final boss dies
 * (or the encounter's completion spell credit fires), or when the character already has the
 * raid's completion achievement. Completions are stored in characters.character_raid_progression
 * and are recorded even while the module is switched off, so turning it on later is fair.
 *
 * GMs (with .gm on) and playerbots are exempt. Players: .progression; GMs: .progression grant/revoke/on/off.
 *
 * Settings live in mod_tiered_progression.conf (next to worldserver.conf, see conf/*.conf.dist)
 * and are re-read by .reload config. The core hooks it uses (PlayerScript::CanEnterMap,
 * OnInstanceCreatureDeath, OnInstanceEncounterCredit) do nothing when the module is not built.
 */

#include "ScriptMgr.h"
#include "Chat.h"
#include "ChatCommand.h"
#include "Config.h"
#include "Creature.h"
#include "DatabaseEnv.h"
#include "Language.h"
#include "Log.h"
#include "Map.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "RBAC.h"
#include "WorldSession.h"

#include <boost/filesystem.hpp>
#include <mutex>
#include <set>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace TieredProgression
{
    enum Expansion : uint8
    {
        EXP_CLASSIC = 0,
        EXP_TBC,
        EXP_WRATH,
        EXP_CATA,
        EXP_MOP,
    };

    struct Raid
    {
        uint32 mapId;
        char const* name;
        uint8 tier;                         // index into Tiers
        std::vector<uint32> finalBosses;    // creature entries: the raid is complete when any of them dies
        std::vector<uint32> creditSpells;   // encounter spell credits that also complete the raid
        std::vector<uint32> achievements;   // raid completion achievements (pre-existing progress)
    };

    struct Tier
    {
        char const* name;
        Expansion expansion;
    };

    static std::vector<Tier> const Tiers =
    {
        { "Tier 1 (Molten Core)",                EXP_CLASSIC }, // 0
        { "Tier 2 (Blackwing Lair)",             EXP_CLASSIC }, // 1
        { "Tier 2.5 (Ahn'Qiraj)",                EXP_CLASSIC }, // 2
        { "Tier 4 (Karazhan, Gruul, Magtheridon)", EXP_TBC  }, // 3
        { "Tier 5 (Serpentshrine, Tempest Keep)", EXP_TBC   }, // 4
        { "Tier 6 (Mount Hyjal, Black Temple)",  EXP_TBC     }, // 5
        { "Tier 6.5 (Sunwell Plateau)",          EXP_TBC     }, // 6
        { "Tier 7 (Naxxramas, Obsidian Sanctum, Eye of Eternity)", EXP_WRATH }, // 7
        { "Tier 8 (Ulduar)",                     EXP_WRATH   }, // 8
        { "Tier 9 (Trial of the Crusader, Onyxia)", EXP_WRATH }, // 9
        { "Tier 10 (Icecrown Citadel, Ruby Sanctum)", EXP_WRATH }, // 10
        { "Tier 11 (Blackwing Descent, Bastion of Twilight, Four Winds)", EXP_CATA }, // 11
        { "Tier 12 (Firelands)",                 EXP_CATA    }, // 12
        { "Tier 13 (Dragon Soul)",               EXP_CATA    }, // 13
        { "Tier 14 (Mogu'shan Vaults, Heart of Fear, Terrace)", EXP_MOP }, // 14
        { "Tier 15 (Throne of Thunder)",         EXP_MOP     }, // 15
        { "Tier 16 (Siege of Orgrimmar)",        EXP_MOP     }, // 16
    };

    static std::vector<Raid> const Raids =
    {
        // Classic
        {  409, "Molten Core",                 0, { 11502 },        { },      { 686 } },
        {  469, "Blackwing Lair",              1, { 11583 },        { },      { 685 } },
        {  509, "Ruins of Ahn'Qiraj",          2, { 15339 },        { },      { 689 } },
        {  531, "Temple of Ahn'Qiraj",         2, { 15727 },        { },      { 687 } },
        // The Burning Crusade
        {  532, "Karazhan",                    3, { 15690 },        { },      { 690 } },
        {  565, "Gruul's Lair",                3, { 19044 },        { },      { 692 } },
        {  544, "Magtheridon's Lair",          3, { 17257 },        { },      { 693 } },
        {  548, "Serpentshrine Cavern",        4, { 21212 },        { },      { 694 } },
        {  550, "Tempest Keep",                4, { 19622 },        { },      { 696 } },
        {  534, "Battle for Mount Hyjal",      5, { 17968 },        { },      { 695 } },
        {  564, "Black Temple",                5, { 22917 },        { },      { 697 } },
        {  580, "Sunwell Plateau",             6, { 25315 },        { },      { 698 } },
        // Wrath of the Lich King
        {  533, "Naxxramas",                   7, { 15990 },        { },      { 576, 577 } },
        {  615, "The Obsidian Sanctum",        7, { 28860 },        { },      { 1876, 625 } },
        {  616, "The Eye of Eternity",         7, { 28859 },        { },      { 622, 623 } },
        {  603, "Ulduar",                      8, { 33288 },        { },      { 2894, 2895 } },
        {  649, "Trial of the Crusader",       9, { 34564 },        { },      { 3917, 3916 } },
        {  249, "Onyxia's Lair",               9, { 10184 },        { },      { 4396, 4397 } },
        {  631, "Icecrown Citadel",           10, { 36597 },        { },      { 4530, 4597 } },
        {  724, "The Ruby Sanctum",           10, { 39863, 40142 }, { },      { 4817, 4815 } },
        // Cataclysm
        {  669, "Blackwing Descent",          11, { 41376 },        { },      { 4842 } },
        {  671, "The Bastion of Twilight",    11, { 43324 },        { },      { 4850 } },
        {  754, "Throne of the Four Winds",   11, { 46753 },        { },      { 4851 } },
        {  720, "Firelands",                  12, { 52409 },        { 102237 }, { 5802 } },
        {  967, "Dragon Soul",                13, { 56173 },        { 111533 }, { 6177 } },
        // Mists of Pandaria
        { 1008, "Mogu'shan Vaults",           14, { 60399, 60400 }, { },      { 6844 } },
        { 1009, "Heart of Fear",              14, { 62837 },        { },      { 6845 } },
        {  996, "Terrace of Endless Spring",  14, { 60999 },        { },      { 6689 } },
        { 1098, "Throne of Thunder",          15, { 68397 },        { },      { 8072 } },
        { 1136, "Siege of Orgrimmar",         16, { 71865 },        { },      { 8679, 8680 } },
    };

    // Experience stops at `level` until every raid of `expansion` is complete.
    struct LevelGate { uint8 level; Expansion expansion; char const* name; };
    static std::vector<LevelGate> const LevelGates =
    {
        { 60, EXP_CLASSIC, "Classic" },
        { 70, EXP_TBC,     "Burning Crusade" },
        { 80, EXP_WRATH,   "Wrath of the Lich King" },
        { 85, EXP_CATA,    "Cataclysm" },
    };

    static bool Enabled = true;     // master switch
    static bool RaidLocks = true;   // tier N raids need tier N-1
    static bool LevelCaps = true;   // 60/70/80/85 caps
    static bool ExemptBots = true;
    static bool Announce = true;

    static std::mutex CacheLock;
    static std::unordered_map<uint32, std::set<uint32>> Completed; // guid low -> raid map ids

    Raid const* FindRaid(uint32 mapId)
    {
        for (Raid const& raid : Raids)
            if (raid.mapId == mapId)
                return &raid;
        return nullptr;
    }

    void LoadPlayer(uint32 guid)
    {
        std::set<uint32> maps;
        if (QueryResult result = CharacterDatabase.PQuery("SELECT map_id FROM character_raid_progression WHERE guid = %u", guid))
        {
            do
                maps.insert((*result)[0].GetUInt32());
            while (result->NextRow());
        }

        std::lock_guard<std::mutex> lock(CacheLock);
        Completed[guid] = std::move(maps);
    }

    void UnloadPlayer(uint32 guid)
    {
        std::lock_guard<std::mutex> lock(CacheLock);
        Completed.erase(guid);
    }

    bool IsRaidComplete(Player* player, Raid const& raid)
    {
        {
            std::lock_guard<std::mutex> lock(CacheLock);
            auto itr = Completed.find(player->GetGUID().GetCounter());
            if (itr != Completed.end() && itr->second.count(raid.mapId))
                return true;
        }

        for (uint32 achievement : raid.achievements)
            if (player->HasAchieved(achievement, true))
                return true;

        return false;
    }

    std::vector<Raid const*> MissingRaidsOfTier(Player* player, uint8 tier)
    {
        std::vector<Raid const*> missing;
        for (Raid const& raid : Raids)
            if (raid.tier == tier && !IsRaidComplete(player, raid))
                missing.push_back(&raid);
        return missing;
    }

    std::vector<Raid const*> MissingRaidsOfExpansion(Player* player, Expansion expansion)
    {
        std::vector<Raid const*> missing;
        for (Raid const& raid : Raids)
            if (Tiers[raid.tier].expansion == expansion && !IsRaidComplete(player, raid))
                missing.push_back(&raid);
        return missing;
    }

    std::string JoinNames(std::vector<Raid const*> const& raids)
    {
        std::ostringstream ss;
        for (size_t i = 0; i < raids.size(); ++i)
            ss << (i ? ", " : "") << raids[i]->name;
        return ss.str();
    }

    bool IsExempt(Player* player)
    {
        if (!Enabled)
            return true;
        if (player->IsGameMaster())
            return true;
        if (ExemptBots && player->GetSession() && player->GetSession()->IsBot())
            return true;
        return false;
    }

    // Level at which this player's experience currently stops (0 = no cap).
    LevelGate const* ActiveLevelGate(Player* player)
    {
        if (!Enabled || !LevelCaps)
            return nullptr;
        for (LevelGate const& gate : LevelGates)
            if (player->GetLevel() <= gate.level && !MissingRaidsOfExpansion(player, gate.expansion).empty())
                return &gate;
        return nullptr;
    }

    void CreditRaid(Map* map, Raid const& raid)
    {
        uint8 tier = raid.tier;
        std::vector<Player*> players;
        for (auto const& ref : map->GetPlayers())
            if (Player* player = ref.GetSource())
                players.push_back(player);

        for (Player* player : players)
        {
            uint32 guid = player->GetGUID().GetCounter();
            bool alreadyComplete = IsRaidComplete(player, raid);
            bool tierWasComplete = MissingRaidsOfTier(player, tier).empty();
            bool expansionWasComplete = MissingRaidsOfExpansion(player, Tiers[tier].expansion).empty();

            {
                std::lock_guard<std::mutex> lock(CacheLock);
                if (!Completed[guid].insert(raid.mapId).second && alreadyComplete)
                    continue;
            }
            CharacterDatabase.PExecute("INSERT IGNORE INTO character_raid_progression (guid, map_id, completed_at) VALUES (%u, %u, UNIX_TIMESTAMP())", guid, raid.mapId);

            if (!Enabled || alreadyComplete || !player->GetSession() || player->GetSession()->IsBot())
                continue;

            ChatHandler handler(player->GetSession());
            handler.PSendSysMessage("|cff00ff00[Progression]|r %s completed!", raid.name);

            if (!tierWasComplete && MissingRaidsOfTier(player, tier).empty())
            {
                if (size_t(tier + 1) < Tiers.size())
                    handler.PSendSysMessage("|cff00ff00[Progression]|r %s cleared. %s is now unlocked!", Tiers[tier].name, Tiers[tier + 1].name);
                else
                    handler.PSendSysMessage("|cff00ff00[Progression]|r %s cleared. You have completed every raid tier!", Tiers[tier].name);
            }

            if (LevelCaps && !expansionWasComplete && MissingRaidsOfExpansion(player, Tiers[tier].expansion).empty())
                for (LevelGate const& gate : LevelGates)
                    if (gate.expansion == Tiers[tier].expansion)
                        handler.PSendSysMessage("|cff00ff00[Progression]|r All %s raids completed: you can now level past %u.", gate.name, gate.level);
        }
    }
}

using namespace TieredProgression;

class tiered_progression_world : public WorldScript
{
public:
    tiered_progression_world() : WorldScript("tiered_progression_world") { }

    void OnConfigLoad(bool reload) override
    {
        // Like mod_playerbots: the module has its own .conf next to worldserver.conf. Reload re-reads it
        // through ConfigMgr::Reload because it is registered with keepOnReload.
        if (!reload)
        {
            boost::filesystem::path dir = boost::filesystem::path(sConfigMgr->GetFilename()).parent_path();
            std::string file = (dir / "mod_tiered_progression.conf").generic_string();
            if (!boost::filesystem::exists(file))
                file += ".dist";

            std::string error;
            if (sConfigMgr->LoadAdditionalFile(file, true, error))
                TC_LOG_INFO("server.loading", "mod_tiered_progression: loaded %s", file.c_str());
            else
                TC_LOG_WARN("server.loading", "mod_tiered_progression: no config (%s), using defaults", error.c_str());
        }

        Enabled = sConfigMgr->GetBoolDefault("TieredProgression.Enable", true);
        RaidLocks = sConfigMgr->GetBoolDefault("TieredProgression.RaidLocks", true);
        LevelCaps = sConfigMgr->GetBoolDefault("TieredProgression.LevelCaps", true);
        ExemptBots = sConfigMgr->GetBoolDefault("TieredProgression.ExemptBots", true);
        Announce = sConfigMgr->GetBoolDefault("TieredProgression.Announce", true);

        TC_LOG_INFO("server.loading", "mod_tiered_progression: %s (raid locks %s, level caps %s)",
            Enabled ? "enabled" : "disabled", RaidLocks ? "on" : "off", LevelCaps ? "on" : "off");
    }

    void OnStartup() override
    {
        // The DB updater only scans the core and mod_playerbots, so the module creates its own table.
        CharacterDatabase.DirectExecute(
            "CREATE TABLE IF NOT EXISTS `character_raid_progression` ("
            "`guid` INT UNSIGNED NOT NULL COMMENT 'characters.guid', "
            "`map_id` SMALLINT UNSIGNED NOT NULL COMMENT 'raid map id', "
            "`completed_at` INT UNSIGNED NOT NULL DEFAULT 0 COMMENT 'unix time', "
            "PRIMARY KEY (`guid`, `map_id`)"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='mod_tiered_progression raid completions'");
    }
};

class tiered_progression_player : public PlayerScript
{
public:
    tiered_progression_player() : PlayerScript("tiered_progression_player") { }

    void OnLogin(Player* player) override
    {
        LoadPlayer(player->GetGUID().GetCounter());

        if (IsExempt(player))
            return;

        if (Announce)
            ChatHandler(player->GetSession()).SendSysMessage("This server is running the |cff4CFF00tiered progression |rmodule. Type .progression to see your raid progress.");

        if (LevelGate const* gate = ActiveLevelGate(player))
            if (player->GetLevel() + 5 >= gate->level)
                ChatHandler(player->GetSession()).PSendSysMessage("|cffff8000[Progression]|r Experience stops at level %u until you complete every %s raid. Type .progression for details.", gate->level, gate->name);
    }

    void OnLogout(Player* player) override
    {
        UnloadPlayer(player->GetGUID().GetCounter());
    }

    void OnDelete(ObjectGuid guid) override
    {
        CharacterDatabase.PExecute("DELETE FROM character_raid_progression WHERE guid = %u", guid.GetCounter());
    }

    bool CanEnterMap(Player* player, uint32 mapId) override
    {
        Raid const* raid = FindRaid(mapId);
        if (!raid || raid->tier == 0 || !RaidLocks || IsExempt(player))
            return true;

        // Already inside (e.g. relog or moving between parts of the same raid)
        if (player->GetMapId() == mapId)
            return true;

        std::vector<Raid const*> missing = MissingRaidsOfTier(player, raid->tier - 1);
        if (missing.empty())
            return true;

        std::string names = JoinNames(missing);
        player->GetSession()->SendNotification("%s is locked. Complete: %s", raid->name, names.c_str());
        ChatHandler(player->GetSession()).PSendSysMessage("|cffff0000[Progression]|r %s (%s) is locked until you complete %s: %s.",
            raid->name, Tiers[raid->tier].name, Tiers[raid->tier - 1].name, names.c_str());
        return false;
    }

    void OnGiveXP(Player* player, uint32& amount, Unit* /*victim*/) override
    {
        if (!amount || IsExempt(player))
            return;

        LevelGate const* gate = ActiveLevelGate(player);
        if (!gate)
            return;

        uint8 level = player->GetLevel();
        if (level >= gate->level)
        {
            amount = 0;
            return;
        }

        // Last level before the gate: never let a single award carry the player past it.
        if (level + 1 == gate->level)
        {
            uint32 cur = player->GetUInt32Value(PLAYER_FIELD_XP);
            uint32 next = player->GetUInt32Value(PLAYER_FIELD_NEXT_LEVEL_XP);
            uint32 remaining = next > cur ? next - cur : 0;
            if (amount > remaining)
                amount = remaining;
        }
    }

    void OnLevelChanged(Player* player, uint8 oldLevel) override
    {
        if (IsExempt(player))
            return;

        // Safety net: rested / Recruit-a-Friend / zone bonuses are added after OnGiveXP and can still
        // carry a player over a gate. Pull them back to the gate level.
        uint8 newLevel = player->GetLevel();
        for (LevelGate const& gate : LevelGates)
        {
            if (oldLevel <= gate.level && newLevel > gate.level && !MissingRaidsOfExpansion(player, gate.expansion).empty())
            {
                player->GiveLevel(gate.level);
                player->SetUInt32Value(PLAYER_FIELD_XP, 0);
                return; // GiveLevel re-enters OnLevelChanged at the gate level and prints the notice
            }
        }

        if (LevelGate const* gate = ActiveLevelGate(player))
            if (player->GetLevel() == gate->level)
                ChatHandler(player->GetSession()).PSendSysMessage("|cffff8000[Progression]|r You have reached level %u. Complete every %s raid to keep leveling: %s.",
                    gate->level, gate->name, JoinNames(MissingRaidsOfExpansion(player, gate->expansion)).c_str());
    }

    void OnInstanceCreatureDeath(Creature* victim) override
    {
        Raid const* raid = FindRaid(victim->GetMapId());
        if (!raid)
            return;

        for (uint32 entry : raid->finalBosses)
            if (victim->GetEntry() == entry)
            {
                CreditRaid(victim->GetMap(), *raid);
                return;
            }
    }

    void OnInstanceEncounterCredit(Map* instance, uint32 creditType, uint32 creditEntry) override
    {
        if (creditType != ENCOUNTER_CREDIT_CAST_SPELL)
            return;

        Raid const* raid = FindRaid(instance->GetId());
        if (!raid)
            return;

        for (uint32 spell : raid->creditSpells)
            if (spell == creditEntry)
            {
                CreditRaid(instance, *raid);
                return;
            }
    }
};

class tiered_progression_commands : public CommandScript
{
public:
    tiered_progression_commands() : CommandScript("tiered_progression_commands") { }

    std::vector<ChatCommand> GetCommands() const override
    {
        static std::vector<ChatCommand> progressionTable =
        {
            { "grant",  &HandleGrant,  rbac::RBAC_PERM_COMMAND_LEVELUP,  Trinity::ChatCommands::Console::No },
            { "revoke", &HandleRevoke, rbac::RBAC_PERM_COMMAND_LEVELUP,  Trinity::ChatCommands::Console::No },
            { "on",     &HandleOn,     rbac::RBAC_PERM_COMMAND_RELOAD_CONFIG, Trinity::ChatCommands::Console::Yes },
            { "off",    &HandleOff,    rbac::RBAC_PERM_COMMAND_RELOAD_CONFIG, Trinity::ChatCommands::Console::Yes },
            { "",       &HandleStatus, rbac::RBAC_PERM_COMMAND_COMMANDS, Trinity::ChatCommands::Console::No },
        };
        static std::vector<ChatCommand> commandTable =
        {
            { "progression", progressionTable, rbac::RBAC_PERM_COMMAND_COMMANDS, Trinity::ChatCommands::Console::No },
        };
        return commandTable;
    }

    static Player* TargetOrSelf(ChatHandler* handler)
    {
        Player* target = handler->getSelectedPlayer();
        return target ? target : handler->GetSession()->GetPlayer();
    }

    static bool HandleStatus(ChatHandler* handler, char const* /*args*/)
    {
        Player* player = handler->GetSession()->GetPlayer();
        if (handler->GetSession()->GetSecurity() > SEC_PLAYER)
            player = TargetOrSelf(handler);

        if (!Enabled)
        {
            handler->SendSysMessage("Tiered progression is disabled on this realm (raid completions are still recorded).");
            return true;
        }

        handler->PSendSysMessage("|cffffd000Raid progression for %s|r (raid locks %s, level caps %s)", player->GetName().c_str(),
            RaidLocks ? "on" : "off", LevelCaps ? "on" : "off");
        bool previousTierDone = true;
        for (uint8 tier = 0; tier < Tiers.size(); ++tier)
        {
            std::ostringstream ss;
            bool tierDone = true;
            for (Raid const& raid : Raids)
            {
                if (raid.tier != tier)
                    continue;
                bool done = IsRaidComplete(player, raid);
                tierDone = tierDone && done;
                ss << (ss.tellp() > 0 ? ", " : "") << (done ? "|cff00ff00" : "|cffff4040") << raid.name << "|r";
            }
            char const* state = tierDone ? "|cff00ff00done|r" : (previousTierDone ? "|cffffff00open|r" : "|cff808080locked|r");
            handler->PSendSysMessage("%s [%s]: %s", Tiers[tier].name, state, ss.str().c_str());
            previousTierDone = tierDone;
        }

        if (LevelGate const* gate = ActiveLevelGate(player))
            handler->PSendSysMessage("Experience stops at level %u until every %s raid is complete.", gate->level, gate->name);
        else
            handler->SendSysMessage("No level cap from raid progression.");
        return true;
    }

    // .progression grant <mapId|all>  /  .progression revoke <mapId|all>  (selected player or self)
    static bool ChangeProgress(ChatHandler* handler, char const* args, bool grant)
    {
        if (!args || !*args)
        {
            handler->PSendSysMessage("Usage: .progression %s <raid map id|all>", grant ? "grant" : "revoke");
            return false;
        }

        Player* target = TargetOrSelf(handler);
        uint32 guid = target->GetGUID().GetCounter();
        std::string arg = args;
        std::vector<Raid const*> raids;
        if (arg == "all")
            for (Raid const& raid : Raids)
                raids.push_back(&raid);
        else if (Raid const* raid = FindRaid(uint32(atoi(args))))
            raids.push_back(raid);
        else
        {
            handler->PSendSysMessage("Unknown raid map id %s.", args);
            return false;
        }

        for (Raid const* raid : raids)
        {
            {
                std::lock_guard<std::mutex> lock(CacheLock);
                if (grant)
                    Completed[guid].insert(raid->mapId);
                else
                    Completed[guid].erase(raid->mapId);
            }
            if (grant)
                CharacterDatabase.PExecute("INSERT IGNORE INTO character_raid_progression (guid, map_id, completed_at) VALUES (%u, %u, UNIX_TIMESTAMP())", guid, raid->mapId);
            else
                CharacterDatabase.PExecute("DELETE FROM character_raid_progression WHERE guid = %u AND map_id = %u", guid, raid->mapId);
        }

        handler->PSendSysMessage("%s %u raid(s) for %s.%s", grant ? "Granted" : "Revoked", uint32(raids.size()), target->GetName().c_str(),
            grant ? "" : " (Raids also count as complete while the character has their completion achievement.)");
        return true;
    }

    // Runtime switch; the config file value comes back on .reload config or restart.
    static bool SetEnabled(ChatHandler* handler, bool on)
    {
        Enabled = on;
        handler->PSendSysMessage("Tiered progression is now %s until the next .reload config or restart. "
            "Set TieredProgression.Enable in mod_tiered_progression.conf to make it permanent.", on ? "ON" : "OFF");
        return true;
    }

    static bool HandleOn(ChatHandler* handler, char const* /*args*/) { return SetEnabled(handler, true); }
    static bool HandleOff(ChatHandler* handler, char const* /*args*/) { return SetEnabled(handler, false); }

    static bool HandleGrant(ChatHandler* handler, char const* args) { return ChangeProgress(handler, args, true); }
    static bool HandleRevoke(ChatHandler* handler, char const* args) { return ChangeProgress(handler, args, false); }
};

void AddSC_mod_tiered_progression()
{
    new tiered_progression_world();
    new tiered_progression_player();
    new tiered_progression_commands();
}
