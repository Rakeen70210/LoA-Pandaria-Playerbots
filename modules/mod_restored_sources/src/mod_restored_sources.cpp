/*
 * mod_restored_sources: MoP 5.4.8 item sources that existed on retail but were missing from this server's data.
 * Each group is toggleable database content (data/sql/world/<Feature>), installed or removed at startup:
 *
 *   PvPVendors       season 12-15 PvP quartermasters on the Serpent's Spine (season 13 prices filled in)
 *   ScenarioCaches   item level 450/463/476 armor in the scenario caches, spec-filtered
 *   BurdenOfEternity carry a Burden of Eternity while opening a Timeless token / cache -> item level 535 piece
 *   MountsAndPets    achievement mount / pet rewards, Sha of Anger and Galleon mounts, Throne of Thunder pets,
 *                    Darkmoon Eye, Jade Crane Chick, Dragon Soul mounts, Mysterious Egg
 *   GarroshWeapons   Garrosh Hellscream's 11 Normal / 11 Heroic weapons
 *   QuestGivers      quest givers / turn-ins for quests that were live in 5.4.8
 *   CooldownRecipes  Celestial Cloth / Hardened Magnificent Hide / Balanced Trillium Ingot recipes as Pandaria world drops
 *   MissingLoot      creature / object / container loot TauriShoot (5.4.8) has and this server lacked
 *   MissingVendors   vendor items TauriShoot has and this server lacked (Challenge Cards, Darkmoon, Blue War Fuel, ...)
 *   QuestFixes       quest giver / turn-in / reward fixes (Patricide, Theramore's Fall, Isle of Thunder lore books,
 *                    Curious Text in Kun-Lai, Anduin for The Murksweats)
 *   VendorSpawns     unspawned vendors whose stock exists (Whizzig, Merchant Tantan)
 *   DarkspearRebellion  Ravika with her 5.3 stock; Kor'kron Lumber / Radical Mojo from the Barrens supply objects
 */

#include "Chat.h"
#include "Config.h"
#include "Log.h"
#include "ModuleContent.h"
#include "Player.h"
#include "ScriptMgr.h"
#include "SpellScript.h"
#include "WorldSession.h"
#include <map>

namespace
{
    static ModuleContentRegistrar const content({
        { "mod_restored_sources", "PvPVendors",       { "RestoredSources.Enable", "RestoredSources.PvPVendors" } },
        { "mod_restored_sources", "ScenarioCaches",   { "RestoredSources.Enable", "RestoredSources.ScenarioCaches" } },
        { "mod_restored_sources", "BurdenOfEternity", { "RestoredSources.Enable", "RestoredSources.BurdenOfEternity" } },
        { "mod_restored_sources", "MountsAndPets",    { "RestoredSources.Enable", "RestoredSources.MountsAndPets" } },
        { "mod_restored_sources", "GarroshWeapons",   { "RestoredSources.Enable", "RestoredSources.GarroshWeapons" } },
        { "mod_restored_sources", "QuestGivers",      { "RestoredSources.Enable", "RestoredSources.QuestGivers" } },
        { "mod_restored_sources", "CooldownRecipes",  { "RestoredSources.Enable", "RestoredSources.CooldownRecipes" } },
        { "mod_restored_sources", "MissingLoot",      { "RestoredSources.Enable", "RestoredSources.MissingLoot" } },
        { "mod_restored_sources", "MissingVendors",   { "RestoredSources.Enable", "RestoredSources.MissingVendors" } },
        { "mod_restored_sources", "QuestFixes",       { "RestoredSources.Enable", "RestoredSources.QuestFixes" } },
        { "mod_restored_sources", "VendorSpawns",     { "RestoredSources.Enable", "RestoredSources.VendorSpawns" } },
        { "mod_restored_sources", "DarkspearRebellion", { "RestoredSources.Enable", "RestoredSources.DarkspearRebellion" } },
    });

    bool BurdenEnabled = true;

    enum
    {
        ITEM_BURDEN_OF_ETERNITY = 103982,
    };

    // item level 496 Timeless piece -> its item level 535 version
    std::map<uint32, uint32> const TimelessEmpowered =
    {
        { 101781, 101870 },
        { 101782, 101871 },
        { 101783, 101872 },
        { 101784, 101873 },
        { 101785, 101874 },
        { 101786, 101875 },
        { 101787, 101876 },
        { 101788, 101877 },
        { 101789, 101878 },
        { 101790, 101879 },
        { 101791, 101880 },
        { 101792, 101881 },
        { 101793, 101882 },
        { 101794, 101883 },
        { 101796, 101885 },
        { 101797, 101886 },
        { 101798, 101887 },
        { 101799, 101888 },
        { 101800, 101889 },
        { 101801, 101890 },
        { 101802, 101891 },
        { 101803, 101892 },
        { 101804, 101893 },
        { 101805, 101894 },
        { 101806, 101895 },
        { 101807, 101896 },
        { 101808, 101897 },
        { 101809, 101898 },
        { 101810, 101899 },
        { 101811, 101900 },
        { 101812, 101901 },
        { 101813, 101902 },
        { 101814, 101903 },
        { 101815, 101904 },
        { 101816, 101905 },
        { 101817, 101906 },
        { 101818, 101907 },
        { 101819, 101908 },
        { 101820, 101909 },
        { 101821, 101910 },
        { 101822, 101911 },
        { 101823, 101912 },
        { 101824, 101913 },
        { 101825, 101914 },
        { 101826, 101915 },
        { 101827, 101916 },
        { 101828, 101917 },
        { 101829, 101918 },
        { 101830, 101919 },
        { 101831, 101920 },
        { 101832, 101921 },
        { 101833, 101922 },
        { 101834, 101923 },
        { 101835, 101924 },
        { 101836, 101925 },
        { 101837, 101926 },
        { 101838, 101927 },
        { 101839, 101928 },
        { 101840, 101929 },
        { 101841, 101930 },
        { 101842, 101931 },
        { 101843, 101932 },
        { 101844, 101933 },
        { 101845, 101934 },
        { 101848, 101935 },
        { 101849, 101936 },
        { 101850, 101937 },
        { 101851, 101938 },
        { 101852, 101939 },
        { 101853, 101940 },
        { 101854, 101941 },
        { 101855, 101942 },
        { 101856, 101943 },
        { 101858, 101945 },
        { 101859, 101946 },
        { 101860, 101947 },
        { 101861, 101948 },
        { 101862, 101949 },
        { 101863, 101950 },
        { 101864, 101951 },
        { 101865, 101952 },
        { 101866, 101953 },
        { 101867, 101954 },
        { 101868, 101955 },
        { 101869, 101956 },
        { 103686, 103986 },
        { 103687, 103987 },
        { 103688, 103988 },
        { 103689, 103989 },
        { 103690, 103990 },
    };

}

class restored_sources_world : public WorldScript
{
public:
    restored_sources_world() : WorldScript("restored_sources_world") { }

    void OnConfigLoad(bool reload) override
    {
        ModuleConfig::Load("mod_restored_sources");
        if (!reload)    // database content switches change with a restart only
            BurdenEnabled = sConfigMgr->GetBoolDefault("RestoredSources.Enable", true)
                && sConfigMgr->GetBoolDefault("RestoredSources.BurdenOfEternity", true);
    }
};

// Burden of Eternity (103982): carrying one while a Timeless armor token or cache creates its piece gives the item
// level 535 version instead of the 496 one and uses up the Burden. The item's spell (147343) has no item target in
// the 5.4.8 client, so the token cannot be clicked directly as on retail.
class restored_sources_player : public PlayerScript
{
public:
    restored_sources_player() : PlayerScript("restored_sources_player") { }

    void OnCreateTimelessItem(Player* player, uint32& itemId) override
    {
        if (!BurdenEnabled)
            return;

        auto empowered = TimelessEmpowered.find(itemId);
        if (empowered == TimelessEmpowered.end() || !player->HasItemCount(ITEM_BURDEN_OF_ETERNITY, 1))
            return;

        ItemPosCountVec dest;
        if (player->CanStoreNewItem(NULL_BAG, NULL_SLOT, dest, empowered->second, 1) != EQUIP_ERR_OK)
            return;

        player->DestroyItemCount(ITEM_BURDEN_OF_ETERNITY, 1, true);
        itemId = empowered->second;
    }
};

// 147343 - Burden of Eternity
class spell_burden_of_eternity : public SpellScript
{
    PrepareSpellScript(spell_burden_of_eternity);

    SpellCastResult CheckCast()
    {
        if (Player* player = GetCaster()->ToPlayer())
            ChatHandler(player->GetSession()).SendSysMessage("Keep the Burden of Eternity in your bags and open a Timeless armor token or cache: it will create the item level 535 version.");
        return SPELL_FAILED_DONT_REPORT;
    }

    void Register() override
    {
        OnCheckCast += SpellCheckCastFn(spell_burden_of_eternity::CheckCast);
    }
};

void AddSC_mod_restored_sources()
{
    new restored_sources_world();
    new restored_sources_player();
    new spell_script<spell_burden_of_eternity>("spell_burden_of_eternity");
}
