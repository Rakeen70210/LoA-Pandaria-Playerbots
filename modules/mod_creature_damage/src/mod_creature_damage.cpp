/*
 * mod_creature_damage: creature melee damage from the client's NpcDamageByClass game tables (as quietpatcher's
 * LoA fork), instead of the old TrinityCore creature_classlevelstats values. Classic and Outland/Northrend/Cataclysm
 * creatures hit noticeably harder (Cataclysm level 81-85 up to ~14x); Pandaria creatures are unchanged.
 * Pure database content (data/sql/world/Damage): creature_classlevelstats.damage_base .. damage_exp3.
 */

#include "Log.h"
#include "ModuleContent.h"
#include "ScriptMgr.h"

namespace
{
    static ModuleContentRegistrar const content({
        { "mod_creature_damage", "Damage", { "CreatureDamage.Enable" } },
    });
}

void AddSC_mod_creature_damage()
{
}
