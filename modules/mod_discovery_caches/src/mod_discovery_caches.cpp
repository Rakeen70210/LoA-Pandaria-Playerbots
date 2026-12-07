/*
 * mod_discovery_caches: 578 hidden world caches (3 in Duskwood, 575 across 115 zones), each holding one stock item.
 * Every character - player or playerbot - can loot each cache once; the cache is never used up for anyone else.
 *
 * The core does the personal loot window (Player::SendLoot / StoreLootItem, GlobalScript::GetPersonalChestClaimId).
 * This module says which chests are caches and maps each to its claim id: the quest id of the old discovery quest
 * (50001-50003, 51001-51575), kept in character_queststatus_rewarded so claims made before the chest conversion
 * still count.
 *
 * Settings: mod_discovery_caches.conf (DiscoveryCaches.*). The caches themselves are database content
 * (data/sql/world/Caches), installed or removed at startup.
 */

#include "Config.h"
#include "GameObject.h"
#include "Log.h"
#include "ModuleContent.h"
#include "Player.h"
#include "ScriptMgr.h"
#include "WorldSession.h"

namespace
{
    bool Enabled = true;
    bool AllowBots = true;

    static ModuleContentRegistrar const content({
        { "mod_discovery_caches", "Caches", { "DiscoveryCaches.Enable" } },
    });
}

class discovery_caches_world : public WorldScript
{
public:
    discovery_caches_world() : WorldScript("discovery_caches_world") { }

    void OnConfigLoad(bool reload) override
    {
        ModuleConfig::Load("mod_discovery_caches");
        // Enable also installs / removes the caches, so it only changes with a restart.
        if (!reload)
            Enabled = sConfigMgr->GetBoolDefault("DiscoveryCaches.Enable", true);
        AllowBots = sConfigMgr->GetBoolDefault("DiscoveryCaches.AllowBots", true);
        TC_LOG_INFO("server.loading", "mod_discovery_caches: %s (playerbots %s)", Enabled ? "enabled" : "disabled",
            AllowBots ? "may loot caches" : "do not loot caches");
    }
};

class discovery_caches_global : public GlobalScript
{
public:
    discovery_caches_global() : GlobalScript("discovery_caches_global") { }

    uint32 GetPersonalChestClaimId(GameObject const* go) override
    {
        if (!Enabled)
            return 0;

        uint32 entry = go->GetEntry();
        if (entry >= 600001 && entry <= 600003)     // Duskwood: old quests 50001-50003
            return entry - 550000;
        if (entry >= 610001 && entry <= 610575)     // world: old quests 51001-51575
            return entry - 559000;
        return 0;
    }

    bool CanLootPersonalChest(Player const* player, GameObject const* go) override
    {
        if (AllowBots || !player->GetSession() || !player->GetSession()->IsBot())
            return true;

        return !GetPersonalChestClaimId(go);
    }
};

void AddSC_mod_discovery_caches()
{
    new discovery_caches_world();
    new discovery_caches_global();
}
