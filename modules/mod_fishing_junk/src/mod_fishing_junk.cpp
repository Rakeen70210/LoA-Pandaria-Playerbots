/*
 * mod_fishing_junk: below the zone's fishing skill a cast catches a fish with (skill / zone skill)^2 chance and junk
 * otherwise (upstream LoA #512, TrinityCore LOOT_MODE_JUNK_FISH). Without the module every cast catches a fish, as since
 * Cataclysm. Fishing pools always give pool loot. The junk items are the fishing_loot_template rows tagged JUNK_FISH.
 */

#include "Config.h"
#include "Log.h"
#include "ModuleContent.h"
#include "Player.h"
#include "ScriptMgr.h"

namespace
{
    bool Enabled = true;
    int32 MinChance = 1;
}

class fishing_junk_world : public WorldScript
{
public:
    fishing_junk_world() : WorldScript("fishing_junk_world") { }

    void OnConfigLoad(bool /*reload*/) override
    {
        ModuleConfig::Load("mod_fishing_junk");
        Enabled = sConfigMgr->GetBoolDefault("FishingJunk.Enable", true);
        MinChance = std::max(0, std::min(100, sConfigMgr->GetIntDefault("FishingJunk.MinChance", 1)));
        TC_LOG_INFO("server.loading", "mod_fishing_junk: %s", Enabled ? "enabled" : "disabled");
    }
};

class fishing_junk_player : public PlayerScript
{
public:
    fishing_junk_player() : PlayerScript("fishing_junk_player") { }

    void OnFishingCatchChance(Player* /*player*/, int32 skill, int32 zoneSkill, int32& chance) override
    {
        if (!Enabled || zoneSkill <= 0)
            return;

        double ratio = double(std::max(skill, 0)) / zoneSkill;
        chance = std::max(MinChance, std::min(chance, int32(ratio * ratio * 100)));
    }
};

void AddSC_mod_fishing_junk()
{
    new fishing_junk_world();
    new fishing_junk_player();
}
