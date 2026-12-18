#ifndef LOA_LEGENDS_COMPANION_LOOKUP_RUNTIME_H
#define LOA_LEGENDS_COMPANION_LOOKUP_RUNTIME_H

// Companion realm lookups, world side (doc/Companion-Chat-Design.md, "Realm lookups").
//
// While the chat bridge answers an owner, its model may ask for facts from this realm's
// own data. The bridge writes a row to legends_companion_lookup (tied to the chat row it
// is answering); this side reads it, answers from the loaded game data (spells, items,
// creatures, quests, areas, the owner's quest log and gear) and, for loot tables and spawn
// places, from asynchronous world DB queries, then writes the answer back as plain text.
//
// Only the companion's owner can cause lookups. Everything here runs on the world thread:
// the poll and the world DB queries are asynchronous and their callbacks run from Update.

#include "Act.h"
#include "Lookup.h"
#include "Runtime.h"

#include "AsyncCallbackProcessor.h"
#include "Bag.h"
#include "DatabaseEnv.h"
#include "DBCStores.h"
#include "GameObject.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "LFGMgr.h"
#include "ObjectMgr.h"
#include "QueryCallback.h"
#include "QuestDef.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "StatsWeightCalculator.h"
#include "WorldDataRevision.h"

#include <functional>
#include <map>
#include <memory>
#include <algorithm>
#include <cmath>
#include <set>
#include <tuple>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace LegendsBots::Companion
{
class Lookups
{
    using Clock = std::chrono::steady_clock;

public:
    explicit Lookups(Runtime& companions) : Companions(companions) { }

    // World thread. Lookups and actions are part of companion chat: on only while chat is. Errands of the
    // companion's own (selling junk and spare gear, repairs) need only the companion runtime.
    void Configure(bool chatEnabled, bool companionsEnabled)
    {
        Enabled = chatEnabled && sConfigMgr->GetBoolDefault("LegendsBots.CompanionChat.Lookups", true);
        Acting = Enabled && sConfigMgr->GetBoolDefault("LegendsBots.CompanionChat.Actions", false);
        Tending = companionsEnabled && sConfigMgr->GetBoolDefault("LegendsBots.CompanionErrands", false);
    }

    bool TendingOn() const { return Tending; }

    bool On() const { return Enabled; }

    // The companion may act on itself from chat (bags, specialization, gear). Needs lookups.
    bool ActionsOn() const { return Acting; }

    // World thread, after the world's templates are loaded.
    void Startup()
    {
        if (Enabled)
            Refresh();
    }

    // World thread. `waiting`: chat scenes are waiting for answers, so lookups may be pending.
    void Update(bool waiting)
    {
        Queries.ProcessReadyCallbacks();
        auto const now = Clock::now();
        for (auto it = Jobs.begin(); it != Jobs.end(); )
        {
            if (now < it->second.deadline)
            {
                ++it;
                continue;
            }
            Job job = std::move(it->second);
            it = Jobs.erase(it);
            Answer(job.id, 1, job.text + (job.text.empty() ? "Nothing found in time." : " (Some details could not be found in time.)"));
        }
        for (auto it = Recent.begin(); it != Recent.end(); )
            it = now >= it->second ? Recent.erase(it) : std::next(it);
        RunErrands();
        Tend();
        if (!waiting || Polling || now < NextPoll)
            return;
        NextPoll = now + std::chrono::milliseconds(250);
        Polling = true;
        Queries.AddCallback(CharacterDatabase.AsyncQuery("SELECT l.id,l.kind,l.query,q.bot_guid,q.speaker_guid,q.owner_speaking,"
            "q.generation,q.memory_epoch,l.chat_id FROM legends_companion_lookup l JOIN legends_companion_chat q ON q.id=l.chat_id "
            "WHERE l.state=0 ORDER BY l.id LIMIT 8").WithCallback([this](QueryResult result)
        {
            Polling = false;
            if (!result)
                return;
            do
            {
                Field* fields = result->Fetch();
                Start(fields[0].GetUInt64(), fields[1].GetString(), fields[2].GetString(), fields[3].GetUInt32(),
                    fields[4].GetUInt32(), fields[5].GetUInt8() != 0, fields[6].GetUInt64(), fields[7].GetUInt64(),
                    fields[8].GetUInt64());
            } while (result->NextRow());
        }));
    }

private:
    struct Job
    {
        uint64 id = 0;
        ObjectGuid owner;
        Clock::time_point started;
        Clock::time_point deadline;
        std::string text;
        uint32 waiting = 0;
    };

    struct Named
    {
        std::string key;
        uint32 id = 0;
    };

    struct Index
    {
        uint64 revision = 0;
        std::vector<Named> items, npcs, titles, quests;
        std::unordered_map<uint32, std::vector<uint32>> lootCreatures;  // creature loot id -> creature entries
        std::unordered_map<uint32, std::vector<uint32>> lootObjects;    // gameobject loot id -> gameobject entries
        std::unordered_map<uint32, uint32> baseEntry;                   // difficulty entry -> base creature entry
        std::unordered_map<uint32, std::vector<uint32>> vendors;        // item -> vendor creature entries
        std::unordered_map<uint32, std::vector<uint32>> rewards;        // item -> quests that give it
        std::unordered_map<uint32, std::vector<uint32>> starters;       // quest -> creature entries that offer it
        std::unordered_map<int32, std::vector<uint32>> zoneQuests;      // zone -> quests
        std::unordered_map<uint32, uint32> spawns;                      // creature entry -> spawn count
        std::unordered_map<uint32, std::vector<uint32>> spawnsOf;       // creature entry -> spawn ids
    };

    struct Spot
    {
        uint32 guid = 0;
        uint32 entry = 0;
        uint32 map = 0;
        uint32 zone = 0;
        uint32 area = 0;
        float x = 0.0f;
        float y = 0.0f;
    };

    // ---- Requests ---------------------------------------------------------------------------------

    void Start(uint64 id, std::string const& kind, std::string const& query, uint32 bot, uint32 speaker, bool ownerSpeaking,
        uint64 generation, uint64 epoch, uint64 chat)
    {
        if (Jobs.count(id) || Recent.count(id))
            return;
        auto const ask = Lookup::ParseAsk(kind);
        if (!Enabled)
            return Answer(id, 2, "Realm lookups are switched off.");
        if (!ask || !Lookup::ValidQuery(*ask, query))
            return Answer(id, 2, "Not a lookup this realm can answer.");
        auto const pair = Companions.Pairing(ObjectGuid(HighGuid::Player, bot));
        Player* owner = pair ? ObjectAccessor::FindConnectedPlayer(pair->owner) : nullptr;
        if (!ownerSpeaking || !pair || pair->owner.GetCounter() != speaker || pair->binding.generation != generation ||
            pair->binding.epoch != epoch || !owner || !owner->IsInWorld())
            return Answer(id, 2, "Only the companion's owner can ask for realm facts.");
        if (Lookup::IsAction(*ask))
        {
            if (!Acting)
                return Answer(id, 2, "Not available now; answer from what you know.");
            Player* bot = Runtime::Managed(*owner, pair->binding.bot);
            std::string text = bot && Errands.count(bot->GetGUID().GetCounter()) && !Errands.at(bot->GetGUID().GetCounter()).finished &&
                *ask != Lookup::Ask::Bags ?
                "Not now: you are still on your way to " + Errands.at(bot->GetGUID().GetCounter()).vendorName + "." :
                bot ? DoAction(*ask, *owner, *bot, pair->binding, query, chat) :
                "You are not with " + owner->GetName() + " right now, so you cannot do that.";
            TC_LOG_INFO("server.legends", "Companion action %s for owner %u: %s", kind.c_str(), owner->GetGUID().GetCounter(),
                text.c_str());
            return Answer(id, 1, text);
        }
        Refresh();
        auto const now = Clock::now();
        Job& job = Jobs[id];
        job.id = id;
        job.owner = owner->GetGUID();
        job.started = now;
        job.deadline = now + std::chrono::milliseconds(3000);
        switch (*ask)
        {
            case Lookup::Ask::Spell: SpellFacts(job, *owner, query); break;
            case Lookup::Ask::Item: ItemFacts(job, *owner, query); break;
            case Lookup::Ask::Npc: NpcFacts(job, *owner, query); break;
            case Lookup::Ask::Quest: QuestFacts(job, *owner, query); break;
            case Lookup::Ask::Zone: ZoneFacts(job, *owner, query); break;
            case Lookup::Ask::MyQuests: QuestLog(job, *owner); break;
            case Lookup::Ask::Next: NextSteps(job, *owner); break;
            case Lookup::Ask::MyGear: Gear(job, *owner); break;
            case Lookup::Ask::Me: Self(job, *owner); break;
            case Lookup::Ask::Specs: SpecFit(job, *owner); break;
            default: break;
        }
        if (auto it = Jobs.find(id); it != Jobs.end() && !it->second.waiting)
            Complete(it->second);
        TC_LOG_INFO("server.legends", "Companion lookup %s for owner %u started.", kind.c_str(), owner->GetGUID().GetCounter());
    }

    // A world DB query whose result adds to a job. The job completes when nothing is pending.
    void Then(Job& job, std::string const& sql, std::function<void(Job&, Player*, QueryResult)> then)
    {
        ++job.waiting;
        uint64 const id = job.id;
        Queries.AddCallback(WorldDatabase.AsyncQuery(sql.c_str()).WithCallback([this, id, then = std::move(then)](QueryResult result)
        {
            auto it = Jobs.find(id);
            if (it == Jobs.end())
                return;
            Player* owner = ObjectAccessor::FindConnectedPlayer(it->second.owner);
            then(it->second, owner && owner->IsInWorld() ? owner : nullptr, result);
            it = Jobs.find(id);
            if (it != Jobs.end() && --it->second.waiting == 0)
                Complete(it->second);
        }));
    }

    void Complete(Job& job)
    {
        uint64 const id = job.id;
        std::string text = job.text.empty() ? "Nothing found." : job.text;
        auto const ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - job.started).count();
        TC_LOG_INFO("server.legends", "Companion lookup %llu answered in %lld ms (%u chars).", (unsigned long long)id,
            (long long)ms, uint32(text.size()));
        Jobs.erase(id);
        Answer(id, 1, text);
    }

    void Answer(uint64 id, uint8 state, std::string text)
    {
        text = Lookup::Clip(text, 1500);
        CharacterDatabase.EscapeString(text);
        CharacterDatabase.PExecute("UPDATE legends_companion_lookup SET state=%u,result='%s' WHERE id=" UI64FMTD " AND state=0",
            uint32(state), text.c_str(), id);
        Recent[id] = Clock::now() + std::chrono::seconds(30);
    }

    // ---- Indexes ----------------------------------------------------------------------------------

    void Refresh()
    {
        if (Data && Data->revision == WorldDataRevision::Templates())
            return;
        auto const started = Clock::now();
        auto index = std::make_unique<Index>();
        index->revision = WorldDataRevision::Templates();
        for (auto const& [id, item] : *sObjectMgr->GetItemTemplateStore())
            if (!item.Name1.empty())
                index->items.push_back({Lookup::Key(item.Name1), id});
        for (auto const& [id, npc] : *sObjectMgr->GetCreatureTemplates())
        {
            if (!npc.Name.empty())
                index->npcs.push_back({Lookup::Key(npc.Name), id});
            if (!npc.SubName.empty())
                index->titles.push_back({Lookup::Key(npc.SubName), id});
            if (npc.lootid)
                index->lootCreatures[npc.lootid].push_back(id);
            for (uint32 difficulty : npc.DifficultyEntry)
                if (difficulty)
                    index->baseEntry[difficulty] = id;
            if (npc.npcflag & UNIT_NPC_FLAG_VENDOR)
                if (VendorItemData const* list = sObjectMgr->GetNpcVendorItemList(id))
                    for (uint32 slot = 0; slot < list->GetItemCount(); ++slot)
                        if (VendorItem const* offer = list->GetItem(slot); offer && offer->Type == ITEM_VENDOR_TYPE_ITEM)
                            index->vendors[offer->item].push_back(id);
        }
        for (auto const& [id, object] : *sObjectMgr->GetGameObjectTemplates())
            if (uint32 loot = object.GetLootId())
                index->lootObjects[loot].push_back(id);
        for (auto const& [id, quest] : sObjectMgr->GetQuestTemplates())
        {
            if (!quest->GetLogTitle().empty())
                index->quests.push_back({Lookup::Key(quest->GetLogTitle()), id});
            for (uint32 item : quest->RewardItemId)
                if (item)
                    index->rewards[item].push_back(id);
            for (uint32 item : quest->RewardChoiceItemId)
                if (item)
                    index->rewards[item].push_back(id);
            if (quest->GetZoneOrSort() > 0)
                index->zoneQuests[quest->GetZoneOrSort()].push_back(id);
        }
        for (auto const& [entry, quest] : *sObjectMgr->GetCreatureQuestRelationMapHACK())
            index->starters[quest].push_back(entry);
        for (auto const& [spawn, data] : sObjectMgr->GetAllCreatureData())
        {
            ++index->spawns[data.id];
            index->spawnsOf[data.id].push_back(spawn);
        }
        Data = std::move(index);
        if (Spells.empty())
        {
            for (uint32 id = 1; id < sSpellMgr->GetSpellInfoStoreSize(); ++id)
                if (SpellInfo const* spell = sSpellMgr->GetSpellInfo(id); spell && spell->SpellName && *spell->SpellName)
                    Spells.push_back({Lookup::Key(spell->SpellName), id});
            for (uint32 id = 1; id < sAreaTableStore.GetNumRows(); ++id)
                if (AreaTableEntry const* area = sAreaTableStore.LookupEntry(id); area && area->area_name && *area->area_name)
                    Areas.push_back({Lookup::Key(area->area_name), id});
        }
        TC_LOG_INFO("server.loading", "mod_legends_bots: companion lookup indexes built in %lld ms (%u items, %u creatures, "
            "%u quests, %u spells).", (long long)std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started).count(),
            uint32(Data->items.size()), uint32(Data->npcs.size()), uint32(Data->quests.size()), uint32(Spells.size()));
    }

    // The best-scoring ids for a name (ties kept), at most `limit`.
    static std::vector<uint32> Find(std::vector<Named> const& names, std::string const& query, std::size_t limit = 24)
    {
        std::vector<std::string> const words = Lookup::Words(query);
        std::vector<std::string> needed;
        for (auto const& word : words)
            if (!Lookup::Filler(word))
                needed.push_back(word);
        std::vector<uint32> best;
        std::unordered_set<uint32> seen;
        uint32 bestScore = ~0u;
        if (needed.empty())
            return best;
        for (Named const& named : names)
        {
            bool all = true;
            for (auto const& word : needed)
                if (named.key.find(word) == std::string::npos)
                {
                    all = false;
                    break;
                }
            if (!all)
                continue;
            auto const score = Lookup::Score(words, named.key);
            if (!score || *score > bestScore)
                continue;
            if (*score < bestScore)
            {
                bestScore = *score;
                best.clear();
                seen.clear();
            }
            if (best.size() < limit && seen.insert(named.id).second)
                best.push_back(named.id);
        }
        return best;
    }

    // ---- Wording ----------------------------------------------------------------------------------

    static std::string Quoted(std::string const& name) { return "\"" + name + "\""; }

    static std::string Join(std::vector<std::string> const& parts)
    {
        std::string text;
        for (auto const& part : parts)
            text += (text.empty() ? "" : ", ") + part;
        return text;
    }

    // Distance from the owner to a spot on their map; very far when elsewhere.
    static double Distance(Spot const& spot, Player* owner)
    {
        return owner && owner->GetMapId() == spot.map ?
            std::hypot(double(spot.x - owner->GetPositionX()), double(spot.y - owner->GetPositionY())) : 1e12;
    }

    static std::string AreaName(uint32 id)
    {
        AreaTableEntry const* area = id ? sAreaTableStore.LookupEntry(id) : nullptr;
        return area && area->area_name ? area->area_name : "";
    }

    static std::string MapName(uint32 id)
    {
        MapEntry const* map = sMapStore.LookupEntry(id);
        return map && map->name ? map->name : "";
    }

    static std::string ClassName(uint32 cls)
    {
        ChrClassesEntry const* entry = sChrClassesStore.LookupEntry(cls);
        return entry && entry->name ? entry->name : "";
    }

    static uint32 FamilyClass(uint32 family)
    {
        switch (family)
        {
            case SPELLFAMILY_WARRIOR: return CLASS_WARRIOR;
            case SPELLFAMILY_PALADIN: return CLASS_PALADIN;
            case SPELLFAMILY_HUNTER: return CLASS_HUNTER;
            case SPELLFAMILY_ROGUE: return CLASS_ROGUE;
            case SPELLFAMILY_PRIEST: return CLASS_PRIEST;
            case SPELLFAMILY_DEATHKNIGHT: return CLASS_DEATH_KNIGHT;
            case SPELLFAMILY_SHAMAN: return CLASS_SHAMAN;
            case SPELLFAMILY_MAGE: return CLASS_MAGE;
            case SPELLFAMILY_WARLOCK: return CLASS_WARLOCK;
            case SPELLFAMILY_MONK: return CLASS_MONK;
            case SPELLFAMILY_DRUID: return CLASS_DRUID;
            default: return 0;
        }
    }

    static char const* PowerName(uint32 power)
    {
        switch (power)
        {
            case POWER_MANA: return "mana";
            case POWER_RAGE: return "rage";
            case POWER_FOCUS: return "focus";
            case POWER_ENERGY: return "energy";
            case POWER_RUNIC_POWER: return "runic power";
            case POWER_SOUL_SHARDS: return "soul shards";
            case POWER_HOLY_POWER: return "holy power";
            case POWER_CHI: return "chi";
            case POWER_SHADOW_ORBS: return "shadow orbs";
            case POWER_BURNING_EMBERS: return "burning embers";
            case POWER_DEMONIC_FURY: return "demonic fury";
            default: return "power";
        }
    }

    static char const* QualityName(uint32 quality)
    {
        static char const* const names[] = {"poor", "common", "uncommon", "rare", "epic", "legendary", "artifact", "heirloom"};
        return quality < 8 ? names[quality] : "";
    }

    static char const* SlotName(uint32 slot)
    {
        static char const* const names[] = {"head", "neck", "shoulders", "shirt", "chest", "waist", "legs", "feet", "wrists",
            "hands", "ring", "ring", "trinket", "trinket", "back", "main hand", "off hand", "ranged", "tabard"};
        return slot < EQUIPMENT_SLOT_END ? names[slot] : "";
    }

    static char const* InventoryName(uint32 type)
    {
        switch (type)
        {
            case INVTYPE_HEAD: return "head";
            case INVTYPE_NECK: return "neck";
            case INVTYPE_SHOULDERS: return "shoulders";
            case INVTYPE_BODY: return "shirt";
            case INVTYPE_CHEST: case INVTYPE_ROBE: return "chest";
            case INVTYPE_WAIST: return "waist";
            case INVTYPE_LEGS: return "legs";
            case INVTYPE_FEET: return "feet";
            case INVTYPE_WRISTS: return "wrists";
            case INVTYPE_HANDS: return "hands";
            case INVTYPE_FINGER: return "ring";
            case INVTYPE_TRINKET: return "trinket";
            case INVTYPE_CLOAK: return "back";
            case INVTYPE_WEAPON: return "one-hand weapon";
            case INVTYPE_SHIELD: return "shield";
            case INVTYPE_RANGED: case INVTYPE_RANGEDRIGHT: return "ranged weapon";
            case INVTYPE_2HWEAPON: return "two-hand weapon";
            case INVTYPE_TABARD: return "tabard";
            case INVTYPE_WEAPONMAINHAND: return "main-hand weapon";
            case INVTYPE_WEAPONOFFHAND: return "off-hand weapon";
            case INVTYPE_HOLDABLE: return "held in off hand";
            case INVTYPE_THROWN: return "thrown weapon";
            case INVTYPE_BAG: return "bag";
            default: return "";
        }
    }

    static char const* StatName(uint32 stat)
    {
        switch (stat)
        {
            case ITEM_MOD_AGILITY: return "Agility";
            case ITEM_MOD_STRENGTH: return "Strength";
            case ITEM_MOD_INTELLECT: return "Intellect";
            case ITEM_MOD_SPIRIT: return "Spirit";
            case ITEM_MOD_STAMINA: return "Stamina";
            case ITEM_MOD_DODGE_RATING: return "dodge";
            case ITEM_MOD_PARRY_RATING: return "parry";
            case ITEM_MOD_HIT_RATING: return "hit";
            case ITEM_MOD_CRIT_RATING: return "critical strike";
            case ITEM_MOD_RESILIENCE_RATING: return "PvP resilience";
            case ITEM_MOD_HASTE_RATING: return "haste";
            case ITEM_MOD_EXPERTISE_RATING: return "expertise";
            case ITEM_MOD_ATTACK_POWER: return "attack power";
            case ITEM_MOD_SPELL_POWER: return "spell power";
            case ITEM_MOD_MASTERY_RATING: return "mastery";
            case ITEM_MOD_PVP_POWER: return "PvP power";
            default: return nullptr;
        }
    }

    static std::string Reaction(Player& owner, CreatureTemplate const& npc)
    {
        FactionTemplateEntry const* mine = owner.GetFactionTemplateEntry();
        FactionTemplateEntry const* theirs = sFactionTemplateStore.LookupEntry(npc.faction);
        if (!mine || !theirs)
            return "";
        return theirs->IsHostileTo(*mine) ? "hostile to you" : theirs->IsFriendlyTo(*mine) ? "friendly to you" : "neutral";
    }

    static std::string Roles(uint32 flags)
    {
        static constexpr std::pair<uint32, char const*> roles[] = {{UNIT_NPC_FLAG_VENDOR, "sells goods"},
            {UNIT_NPC_FLAG_TRAINER, "trains"}, {UNIT_NPC_FLAG_FLIGHTMASTER, "flight master"},
            {UNIT_NPC_FLAG_INNKEEPER, "innkeeper"}, {UNIT_NPC_FLAG_REPAIR, "repairs"}, {UNIT_NPC_FLAG_BANKER, "banker"},
            {UNIT_NPC_FLAG_AUCTIONEER, "auctioneer"}, {UNIT_NPC_FLAG_STABLEMASTER, "stable master"},
            {UNIT_NPC_FLAG_BATTLEMASTER, "battlemaster"}, {UNIT_NPC_FLAG_QUESTGIVER, "gives quests"}};
        std::vector<std::string> found;
        for (auto const& [flag, word] : roles)
            if (flags & flag)
                found.push_back(word);
        return Lookup::List(found, 4);
    }

    static char const* RankWord(uint32 rank)
    {
        switch (rank)
        {
            case CREATURE_ELITE_ELITE: return "elite";
            case CREATURE_ELITE_RAREELITE: return "rare elite";
            case CREATURE_ELITE_WORLDBOSS: return "boss";
            case CREATURE_ELITE_RARE: return "rare";
            default: return "";
        }
    }

    static std::string Levels(uint32 low, uint32 high)
    {
        return low == high ? "level " + std::to_string(low) : "levels " + std::to_string(low) + "-" + std::to_string(high);
    }

    // "in Halfhill Market, Valley of the Four Winds (53.2, 51.6), about 120 yards north-east of you", or
    // "inside Siege of Orgrimmar".
    static std::string Where(Spot const& spot, Player* owner)
    {
        MapEntry const* map = sMapStore.LookupEntry(spot.map);
        if (map && map->IsDungeon())
            return "inside " + MapName(spot.map);
        uint32 const zone = spot.zone ? spot.zone : 0;
        std::string const zoneName = AreaName(zone);
        std::string const areaName = spot.area && spot.area != zone ? AreaName(spot.area) : "";
        std::string text = zoneName.empty() ? "on " + MapName(spot.map) : "in " + (areaName.empty() ? "" : areaName + ", ") + zoneName;
        if (zone)
        {
            float x = spot.x, y = spot.y;
            sDBCManager.Map2ZoneCoordinates(x, y, zone);
            if (x > 0.0f && x < 100.0f && y > 0.0f && y < 100.0f)
                text += " (" + Lookup::MapPoint(x, y) + ")";
        }
        if (owner && owner->GetMapId() == spot.map)
            text += ", " + Lookup::Away(owner->GetPositionX(), owner->GetPositionY(), spot.x, spot.y) +
                (Lookup::Away(owner->GetPositionX(), owner->GetPositionY(), spot.x, spot.y) == "right here" ? "" : " of you");
        return text;
    }

    static std::string Ids(std::vector<uint32> const& ids)
    {
        std::string text;
        for (uint32 id : ids)
            text += (text.empty() ? "" : ",") + std::to_string(id);
        return text;
    }

    // The spot of `entry` nearest the owner (same map first), if any.
    static Spot const* Nearest(std::vector<Spot> const& spots, uint32 entry, Player* owner)
    {
        Spot const* best = nullptr;
        double bestDistance = 0.0;
        for (Spot const& spot : spots)
        {
            if (spot.entry != entry)
                continue;
            double const distance = owner && owner->GetMapId() == spot.map ?
                std::hypot(double(spot.x - owner->GetPositionX()), double(spot.y - owner->GetPositionY())) : 1e9;
            if (!best || distance < bestDistance)
            {
                best = &spot;
                bestDistance = distance;
            }
        }
        return best;
    }

    // Where creatures are: for each entry its spawn nearest the owner (from the loaded spawn data; on `map`
    // only, when given), nearest first and at most `keep`; zone and area then come from the world DB.
    void Places(Job& job, std::vector<uint32> const& entries, std::function<void(Job&, Player*, std::vector<Spot> const&)> then,
        uint32 map = ~0u, std::size_t keep = 400)
    {
        Player* owner = ObjectAccessor::FindConnectedPlayer(job.owner);
        std::vector<Spot> spots;
        for (uint32 entry : entries)
        {
            auto const it = Data->spawnsOf.find(entry);
            if (it == Data->spawnsOf.end())
                continue;
            Spot best;
            double bestDistance = 0.0;
            for (uint32 guid : it->second)
            {
                CreatureData const* data = sObjectMgr->GetCreatureData(guid);
                if (!data || (map != ~0u && data->mapId != map))
                    continue;
                Spot const spot{guid, entry, data->mapId, 0, 0, data->posX, data->posY};
                double const distance = Distance(spot, owner);
                if (!best.guid || distance < bestDistance)
                {
                    best = spot;
                    bestDistance = distance;
                }
            }
            if (best.guid)
                spots.push_back(best);
        }
        std::stable_sort(spots.begin(), spots.end(), [owner](Spot const& a, Spot const& b) { return Distance(a, owner) < Distance(b, owner); });
        if (spots.size() > keep)
            spots.resize(keep);
        if (spots.empty())
            return then(job, owner && owner->IsInWorld() ? owner : nullptr, spots);
        std::string guids;
        for (Spot const& spot : spots)
            guids += (guids.empty() ? "" : ",") + std::to_string(spot.guid);
        Then(job, "SELECT guid,zoneId,areaId FROM creature WHERE guid IN (" + guids + ")",
            [spots, then = std::move(then)](Job& job, Player* owner, QueryResult result) mutable
        {
            if (result)
                do
                {
                    Field* f = result->Fetch();
                    for (Spot& spot : spots)
                        if (spot.guid == f[0].GetUInt32())
                        {
                            spot.zone = f[1].GetUInt32();
                            spot.area = f[2].GetUInt32();
                        }
                } while (result->NextRow());
            then(job, owner, spots);
        });
    }

    static std::string Standing(Player& owner, Quest const& quest)
    {
        uint32 const id = quest.GetQuestId();
        if (owner.GetQuestRewardStatus(id))
            return owner.GetName() + " has done it";
        switch (owner.GetQuestStatus(id))
        {
            case QUEST_STATUS_COMPLETE: return owner.GetName() + " has it done and ready to turn in";
            case QUEST_STATUS_INCOMPLETE: return owner.GetName() + " has it in the quest log: " + Progress(owner, quest);
            case QUEST_STATUS_FAILED: return owner.GetName() + " failed it";
            default: break;
        }
        if (owner.CanTakeQuest(&quest, false))
            return owner.GetName() + " can take it now";
        if (!owner.SatisfyQuestLevel(&quest, false))
            return owner.GetName() + " needs level " + std::to_string(quest.GetMinLevel()) + " for it";
        if (!owner.SatisfyQuestPreviousQuest(&quest, false))
        {
            Quest const* previous = quest.GetPrevQuestId() > 0 ? sObjectMgr->GetQuestTemplate(uint32(quest.GetPrevQuestId())) : nullptr;
            return owner.GetName() + " must first do " + (previous ? Quoted(previous->GetLogTitle()) : std::string("an earlier quest"));
        }
        if (!owner.SatisfyQuestClass(&quest, false) || !owner.SatisfyQuestRace(&quest, false))
            return "it is not for " + owner.GetName() + "'s race, faction or class";
        if (!owner.SatisfyQuestReputation(&quest, false))
            return owner.GetName() + " needs a different reputation standing for it";
        return owner.GetName() + " cannot take it right now";
    }

    static std::string ObjectiveName(QuestObjective const& objective)
    {
        if (!objective.Description.empty())
            return objective.Description;
        switch (objective.Type)
        {
            case QUEST_OBJECTIVE_MONSTER:
            case QUEST_OBJECTIVE_TALKTO:
                if (CreatureTemplate const* npc = sObjectMgr->GetCreatureTemplate(objective.ObjectID))
                    return npc->Name;
                break;
            case QUEST_OBJECTIVE_ITEM:
                if (ItemTemplate const* item = sObjectMgr->GetItemTemplate(objective.ObjectID))
                    return item->Name1;
                break;
            case QUEST_OBJECTIVE_GAMEOBJECT:
                if (GameObjectTemplate const* object = sObjectMgr->GetGameObjectTemplate(objective.ObjectID))
                    return object->name;
                break;
            default:
                break;
        }
        return "";
    }

    // "3/8 Kobold Vermin slain, 0/1 Gold Dust" (with the owner's counts when it is in their log).
    static std::string Progress(Player& owner, Quest const& quest)
    {
        bool const inLog = owner.FindQuestSlot(quest.GetQuestId()) < MAX_QUEST_LOG_SIZE;
        std::vector<std::string> parts;
        for (QuestObjective const& objective : quest.GetObjectives())
        {
            std::string const name = ObjectiveName(objective);
            if (name.empty())
                continue;
            if (objective.Type == QUEST_OBJECTIVE_MONEY || objective.Type == QUEST_OBJECTIVE_MIN_REPUTATION ||
                objective.Type == QUEST_OBJECTIVE_MAX_REPUTATION || objective.Type == QUEST_OBJECTIVE_LEARNSPELL ||
                objective.Type == QUEST_OBJECTIVE_AREATRIGGER || objective.Amount <= 1)
                parts.push_back(name + (inLog && owner.IsQuestObjectiveComplete(&quest, objective) ? " (done)" : ""));
            else
            {
                uint32 have = 0;
                if (inLog)
                    have = objective.Type == QUEST_OBJECTIVE_ITEM ? owner.GetItemCount(objective.ObjectID) :
                        owner.GetQuestObjectiveCounter(objective.ID);
                parts.push_back((inLog ? std::to_string(std::min<uint32>(have, uint32(objective.Amount))) + "/" : "") +
                    std::to_string(objective.Amount) + " " + name);
            }
        }
        return parts.empty() ? "no listed objectives" : Lookup::List(parts, 4);
    }

    static std::string QuestName(Quest const& quest)
    {
        std::string text = Quoted(quest.GetLogTitle());
        if (quest.GetQuestLevel() > 0)
            text += " (level " + std::to_string(quest.GetQuestLevel()) + ")";
        return text;
    }

    // ---- Spells -----------------------------------------------------------------------------------

    void SpellFacts(Job& job, Player& owner, std::string const& query)
    {
        std::vector<uint32> const ids = Find(Spells, query, 64);
        if (ids.empty())
        {
            job.text = "No spell called " + Quoted(query) + " in this realm's data.";
            return;
        }
        Player* bot = nullptr;
        if (auto const pair = Companions.Pairing(owner.GetGUID()))
            bot = Runtime::Managed(owner, pair->binding.bot);
        uint32 const ownerClass = owner.GetClass();
        auto const rank = [&](uint32 id)
        {
            SpellInfo const* spell = sSpellMgr->GetSpellInfo(id);
            auto const skills = sSpellMgr->GetSkillLineAbilityMapBounds(id);
            bool const learnable = skills.first != skills.second;
            if (owner.HasSpell(id))
                return 0;
            if (bot && bot->HasSpell(id))
                return 1;
            if (learnable && FamilyClass(spell->SpellFamilyName) == ownerClass)
                return 2;
            if (learnable)
                return 3;
            return FamilyClass(spell->SpellFamilyName) ? 4 : 5;
        };
        uint32 best = ids.front();
        for (uint32 id : ids)
            if (rank(id) < rank(best))
                best = id;
        SpellInfo const* spell = sSpellMgr->GetSpellInfo(best);
        uint32 const cls = FamilyClass(spell->SpellFamilyName);
        std::string text = spell->SpellName;
        if (spell->Rank && *spell->Rank)
            text += " (" + std::string(spell->Rank) + ")";
        text += cls ? ", a " + ClassName(cls) + " spell" : ", a spell";
        uint32 const level = spell->SpellLevel ? spell->SpellLevel : spell->BaseLevel;
        if (level > 1 && cls)
            text += " from level " + std::to_string(level);
        text += ":";
        std::vector<std::string> facts;
        if (spell->IsPassive())
            facts.push_back("passive");
        else
        {
            uint32 const cast = spell->CalcCastTime();
            facts.push_back(cast ? Lookup::Duration(cast) + " cast" : "instant");
            uint32 const cooldown = std::max(spell->RecoveryTime, spell->CategoryRecoveryTime);
            facts.push_back(cooldown ? Lookup::Duration(cooldown) + " cooldown" : "no cooldown");
        }
        int32 const duration = spell->GetMaxDuration();
        if (duration > 0)
            facts.push_back("lasts " + Lookup::Duration(uint64(duration)));
        float const range = spell->GetMaxRange(false);
        if (!spell->IsPassive() && range > 5.5f)
            facts.push_back(std::to_string(int32(range + 0.5f)) + " yard range");
        if (owner.HasSpell(best))
            if (SpellPowerEntry const* power = spell->GetSpellPowerEntry(&owner))
            {
                int32 const cost = spell->CalcPowerCost(&owner, spell->GetSchoolMask());
                if (cost > 0)
                    facts.push_back("costs " + std::to_string(cost) + " " + PowerName(power->PowerType));
            }
        text += " " + Join(facts) + ".";
        if (cls == ownerClass)
            text += owner.HasSpell(best) ? " " + owner.GetName() + " knows it." : " " + owner.GetName() + " does not know it yet.";
        else if (bot && cls == bot->GetClass())
            text += bot->HasSpell(best) ? " You know it." : " You do not know it yet.";
        if (ids.size() > 1 && cls)
            text += " (Other spells share the name; this is the player's.)";
        job.text = text;
    }

    // ---- Items ------------------------------------------------------------------------------------

    static std::string ItemLine(ItemTemplate const& item)
    {
        std::string text = Quoted(item.Name1) + ": ";
        std::string const kind = InventoryName(item.InventoryType);
        text += std::string(QualityName(item.Quality)) + (kind.empty() ? " item" : " " + kind);
        text += ", item level " + std::to_string(item.ItemLevel);
        if (item.RequiredLevel > 1)
            text += ", needs level " + std::to_string(item.RequiredLevel);
        std::vector<std::string> stats;
        for (auto const& stat : item.ItemStat)
            if (char const* name = StatName(stat.ItemStatType))
                stats.push_back(stat.ItemStatValue > 0 ? "+" + std::to_string(stat.ItemStatValue) + " " + name : name);
        if (!stats.empty())
            text += ", with " + Lookup::List(stats, 5);
        if (item.Armor && item.Class == ITEM_CLASS_ARMOR)
            text += ", " + std::to_string(item.Armor) + " armor";
        std::vector<std::string> effects;
        for (auto const& use : item.Spells)
            if (use.SpellId > 0)
                if (SpellInfo const* spell = sSpellMgr->GetSpellInfo(uint32(use.SpellId)); spell && spell->SpellName && *spell->SpellName)
                    effects.push_back(std::string(use.SpellTrigger == ITEM_SPELLTRIGGER_ON_USE ? "use: " :
                        use.SpellTrigger == ITEM_SPELLTRIGGER_ON_EQUIP ? "equip: " : "chance: ") + spell->SpellName);
        if (!effects.empty())
            text += " (" + Lookup::List(effects, 2) + ")";
        return text + ".";
    }

    static std::string LootModes(std::string const& modes)
    {
        static constexpr std::pair<std::string_view, char const*> words[] = {{"DUNGEON_NORMAL", "normal"},
            {"DUNGEON_HEROIC", "heroic"}, {"RAID_10MAN_NORMAL", "10 normal"}, {"RAID_25MAN_NORMAL", "25 normal"},
            {"RAID_10MAN_HEROIC", "10 heroic"}, {"RAID_25MAN_HEROIC", "25 heroic"}, {"RAID_25MAN_LFR", "raid finder"},
            {"DUNGEON_CHALLENGE", "challenge mode"}, {"RAID_1025MAN_FLEX", "flexible"}, {"SCENARIO_HEROIC", "heroic scenario"},
            {"SCENARIO_NORMAL", "scenario"}};
        std::vector<std::string> found;
        for (auto const& [token, word] : words)
            if (modes.find(token) != std::string::npos && std::find(found.begin(), found.end(), word) == found.end())
                found.push_back(word);
        return found.empty() ? "" : Lookup::List(found, 6);
    }

    void ItemFacts(Job& job, Player& owner, std::string const& query)
    {
        std::vector<uint32> ids = Find(Data->items, query, 12);
        if (ids.empty())
        {
            job.text = "No item called " + Quoted(query) + " in this realm's data.";
            return;
        }
        // Versions of one item (raid difficulties) share a name: describe the one the owner has, else the lowest.
        std::sort(ids.begin(), ids.end());
        uint32 main = ids.front();
        for (uint32 id : ids)
            if (owner.GetItemCount(id, true))
            {
                main = id;
                break;
            }
        ItemTemplate const* item = sObjectMgr->GetItemTemplate(main);
        std::string text = ItemLine(*item);
        std::vector<uint32> levels;
        for (uint32 id : ids)
            if (ItemTemplate const* other = sObjectMgr->GetItemTemplate(id); other && other->Name1 == item->Name1 && id != main)
                levels.push_back(other->ItemLevel);
        if (!levels.empty())
        {
            std::sort(levels.begin(), levels.end());
            levels.erase(std::unique(levels.begin(), levels.end()), levels.end());
            text += " Other versions have item level " + (levels.size() == 1 ? std::to_string(levels.front()) :
                std::to_string(levels.front()) + " to " + std::to_string(levels.back())) + ".";
        }
        if (uint32 const count = owner.GetItemCount(main, true))
            text += " " + owner.GetName() + " has " + std::to_string(count) + ".";
        if (item->InventoryType != INVTYPE_NON_EQUIP && item->InventoryType != INVTYPE_BAG)
        {
            if (owner.CanUseItem(item) != EQUIP_ERR_OK)
                text += " " + owner.GetName() + " cannot use it now.";
            else if (std::string const gain = Upgrade(owner, *item); !gain.empty())
                text += " For " + owner.GetName() + ": " + gain + ".";
        }
        // Vendors and quest rewards from the loaded data.
        std::vector<uint32> vendors;
        std::vector<std::string> quests;
        for (uint32 id : ids)
        {
            if (auto it = Data->vendors.find(id); it != Data->vendors.end())
                for (uint32 vendor : it->second)
                    if (Data->spawns.count(vendor) && std::find(vendors.begin(), vendors.end(), vendor) == vendors.end())
                        vendors.push_back(vendor);
            if (auto it = Data->rewards.find(id); it != Data->rewards.end())
                for (uint32 questId : it->second)
                    if (Quest const* quest = sObjectMgr->GetQuestTemplate(questId))
                        quests.push_back(QuestName(*quest));
        }
        if (!quests.empty())
            text += " Reward from " + Lookup::List(quests, 3) + ".";
        job.text = text;
        // The two vendors nearest the owner.
        std::size_t const sellers = vendors.size();
        Places(job, vendors, [sellers](Job& job, Player* owner, std::vector<Spot> const& spots)
        {
            std::vector<std::string> names;
            for (Spot const& spot : spots)
                if (CreatureTemplate const* npc = sObjectMgr->GetCreatureTemplate(spot.entry))
                    names.push_back(npc->Name + " " + Where(spot, owner));
            if (names.empty())
                return;
            job.text += " Sold by " + Join(names) + (sellers > names.size() ? " and " + std::to_string(sellers - names.size()) +
                (sellers - names.size() == 1 ? " other vendor" : " other vendors") : "") + ".";
        }, ~0u, 2);
        std::string const list = Ids(ids);
        Then(job, "SELECT 'c',entry,ChanceOrQuestChance,lootmode FROM creature_loot_template WHERE item IN (" + list + ") AND mincountOrRef>0 "
            "UNION ALL SELECT 'c',l.entry,0,l.lootmode FROM creature_loot_template l WHERE l.mincountOrRef<0 AND l.item IN ("
            "SELECT r.entry FROM reference_loot_template r WHERE r.item IN (" + list + ") AND r.mincountOrRef>0 UNION "
            "SELECT r2.entry FROM reference_loot_template r2 WHERE r2.mincountOrRef<0 AND r2.item IN (SELECT r.entry FROM "
            "reference_loot_template r WHERE r.item IN (" + list + ") AND r.mincountOrRef>0)) "
            "UNION ALL SELECT 'g',entry,ChanceOrQuestChance,lootmode FROM gameobject_loot_template WHERE item IN (" + list + ") AND mincountOrRef>0 "
            "UNION ALL SELECT 'g',l.entry,0,l.lootmode FROM gameobject_loot_template l WHERE l.mincountOrRef<0 AND l.item IN ("
            "SELECT r.entry FROM reference_loot_template r WHERE r.item IN (" + list + ") AND r.mincountOrRef>0) LIMIT 300",
            [this](Job& job, Player*, QueryResult result) { Drops(job, result); });
    }

    void Drops(Job& job, QueryResult const& result)
    {
        struct Drop
        {
            uint32 entry = 0;
            float chance = 0.0f;   // 0: from a shared loot table, chance not known per item
            std::string modes;
        };
        std::vector<Drop> creatures;
        std::vector<std::string> objects;
        if (result)
            do
            {
                Field* f = result->Fetch();
                std::string const source = f[0].GetString();
                uint32 const loot = f[1].GetUInt32();
                float const chance = std::abs(f[2].GetFloat());
                std::string const modes = LootModes(f[3].GetString());
                if (source == "c")
                {
                    if (auto it = Data->lootCreatures.find(loot); it != Data->lootCreatures.end())
                        for (uint32 entry : it->second)
                        {
                            auto const base = Data->baseEntry.find(entry);
                            uint32 const shown = base != Data->baseEntry.end() ? base->second : entry;
                            auto same = std::find_if(creatures.begin(), creatures.end(), [&](Drop const& d) { return d.entry == shown; });
                            if (same == creatures.end())
                                creatures.push_back({shown, chance, modes});
                            else
                            {
                                same->chance = std::max(same->chance, chance);
                                if (!modes.empty() && same->modes.find(modes) == std::string::npos)
                                    same->modes += (same->modes.empty() ? "" : ", ") + modes;
                            }
                        }
                }
                else if (auto it = Data->lootObjects.find(loot); it != Data->lootObjects.end())
                    for (uint32 entry : it->second)
                        if (GameObjectTemplate const* object = sObjectMgr->GetGameObjectTemplate(entry))
                            if (std::find(objects.begin(), objects.end(), object->name) == objects.end())
                                objects.push_back(object->name);
            } while (result->NextRow());
        if (!objects.empty())
            job.text += " Found in " + Lookup::List(objects, 2) + ".";
        if (creatures.empty())
        {
            if (objects.empty() && job.text.find("Sold by") == std::string::npos && job.text.find("Reward from") == std::string::npos)
                job.text += " No source for it in this realm's loot, vendor or quest data.";
            return;
        }
        // Bosses and likely drops first; spawned creatures only.
        std::sort(creatures.begin(), creatures.end(), [](Drop const& a, Drop const& b)
        {
            CreatureTemplate const* ta = sObjectMgr->GetCreatureTemplate(a.entry);
            CreatureTemplate const* tb = sObjectMgr->GetCreatureTemplate(b.entry);
            bool const bossA = ta && ta->rank == CREATURE_ELITE_WORLDBOSS, bossB = tb && tb->rank == CREATURE_ELITE_WORLDBOSS;
            if (bossA != bossB)
                return bossA;
            return (a.chance == 0.0f ? 100.0f : a.chance) > (b.chance == 0.0f ? 100.0f : b.chance);
        });
        std::vector<uint32> entries;
        std::size_t const total = creatures.size();
        for (Drop const& drop : creatures)
            if (Data->spawns.count(drop.entry) && entries.size() < 3)
                entries.push_back(drop.entry);
        if (entries.empty())
            entries.push_back(creatures.front().entry);
        Places(job, entries, [creatures, entries, total](Job& job, Player* owner, std::vector<Spot> const& spots)
        {
            std::vector<std::string> from;
            for (uint32 entry : entries)
            {
                CreatureTemplate const* npc = sObjectMgr->GetCreatureTemplate(entry);
                auto const drop = std::find_if(creatures.begin(), creatures.end(), [&](auto const& d) { return d.entry == entry; });
                if (!npc || drop == creatures.end())
                    continue;
                std::string line = npc->Name;
                if (Spot const* spot = Nearest(spots, entry, owner))
                    line += " " + Where(*spot, owner);
                std::vector<std::string> notes;
                if (!drop->modes.empty())
                    notes.push_back(drop->modes);
                if (drop->chance > 0.0f)
                    notes.push_back(drop->chance < 1.0f ? "under 1%" : Lookup::Format("%.0f", drop->chance) + "%");
                if (!notes.empty())
                    line += " (" + Lookup::List(notes, 2) + ")";
                from.push_back(line);
            }
            if (!from.empty())
                job.text += " Drops from " + (total > from.size() ? Join(from) + " and " + std::to_string(total - from.size()) +
                    (total - from.size() == 1 ? " other creature" : " other creatures") : Lookup::List(from, 3)) + ".";
        });
    }

    // How an equippable item compares with what the owner wears in its slot, by the owner's
    // specialization's stat weights (as playerbots scores gear). Empty when it is not equippable.
    static std::vector<uint8> SlotsFor(Player& owner, ItemTemplate const& item)
    {
        uint8 const slot = owner.FindEquipSlot(&item, NULL_SLOT, true);
        if (slot == NULL_SLOT)
            return {};
        if (item.InventoryType == INVTYPE_FINGER)
            return {EQUIPMENT_SLOT_FINGER1, EQUIPMENT_SLOT_FINGER2};
        if (item.InventoryType == INVTYPE_TRINKET)
            return {EQUIPMENT_SLOT_TRINKET1, EQUIPMENT_SLOT_TRINKET2};
        return {slot};
    }

    static float Worn(StatsWeightCalculator& weights, Player& owner, uint8 slot, Item** worn)
    {
        Item* item = owner.GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
        if (worn)
            *worn = item;
        return item ? weights.CalculateItem(item->GetEntry(), item->GetItemRandomPropertyId(), slot) : 0.0f;
    }

    static std::string Upgrade(Player& owner, ItemTemplate const& item)
    {
        std::vector<uint8> const slots = SlotsFor(owner, item);
        if (slots.empty())
            return "";
        StatsWeightCalculator weights(&owner);
        float const score = weights.CalculateItem(item.ItemId, 0, slots.front());
        uint8 weakest = slots.front();
        Item* worn = nullptr;
        float wornScore = Worn(weights, owner, weakest, &worn);
        for (uint8 slot : slots)
        {
            Item* other = nullptr;
            float const otherScore = Worn(weights, owner, slot, &other);
            if (otherScore < wornScore)
            {
                weakest = slot;
                worn = other;
                wornScore = otherScore;
            }
        }
        if (!worn)
            return std::string("fills the empty ") + SlotName(weakest) + " slot";
        if (worn->GetEntry() == item.ItemId)
            return "already worn";
        return Lookup::Gain(score, wornScore) + " versus the worn " + Quoted(worn->GetTemplate()->Name1) +
            " (item level " + std::to_string(worn->GetTemplate()->ItemLevel) + ")";
    }

    // ---- Creatures --------------------------------------------------------------------------------

    void NpcFacts(Job& job, Player& owner, std::string const& query)
    {
        // Titles such as "Innkeeper" or "Flight Master" are shared by hundreds: keep them all, the nearest wins.
        std::vector<uint32> ids = Find(Data->npcs, query, 2000);
        std::vector<uint32> const titled = Find(Data->titles, query, 2000);
        if (ids.empty() || (!titled.empty() && *Lookup::Score(Lookup::Words(query), Lookup::Key(
            sObjectMgr->GetCreatureTemplate(titled.front())->SubName)) == 0u))
            ids.insert(ids.begin(), titled.begin(), titled.end());
        ids.erase(std::remove_if(ids.begin(), ids.end(), [&](uint32 id) { return !Data->spawns.count(id); }), ids.end());
        if (ids.empty())
        {
            job.text = "No spawned creature or NPC called " + Quoted(query) + " in this realm's data.";
            return;
        }
        std::stable_sort(ids.begin(), ids.end(), [&](uint32 a, uint32 b) { return Data->spawns[a] > Data->spawns[b]; });
        // Of several with the name or title ("innkeeper", "flight master"), the one nearest the owner on their
        // map; otherwise the one with the most spawns.
        Places(job, ids, [this, ids](Job& job, Player* owner, std::vector<Spot> const& here)
        {
            if (!here.empty())
                return Report(job, owner, here.front().entry, here);
            uint32 const main = ids.front();
            Places(job, {main}, [this, main](Job& job, Player* owner, std::vector<Spot> const& spots) { Report(job, owner, main, spots); });
        }, owner.GetMapId(), 1);
    }

    void Report(Job& job, Player* owner, uint32 main, std::vector<Spot> const& spots)
    {
        CreatureTemplate const* npc = sObjectMgr->GetCreatureTemplate(main);
        if (!owner || !npc)
            return;
        job.text = Describe(*owner, *npc);
        if (Spot const* spot = Nearest(spots, main, owner))
        {
            uint32 const count = Data->spawns[main];
            job.text += " Found " + Where(*spot, owner) + (count > 1 ? " (the nearest of " + std::to_string(count) + ")" : "") + ".";
        }
        if (npc->lootid)
            Then(job, "SELECT item,ChanceOrQuestChance FROM creature_loot_template WHERE entry=" + std::to_string(npc->lootid) +
                " AND mincountOrRef>0 UNION ALL SELECT r.item,r.ChanceOrQuestChance FROM reference_loot_template r WHERE r.mincountOrRef>0 "
                "AND r.entry IN (SELECT item FROM creature_loot_template WHERE entry=" + std::to_string(npc->lootid) +
                " AND mincountOrRef<0) LIMIT 400", [](Job& job, Player*, QueryResult result) { Notable(job, result); });
    }

    std::string Describe(Player& owner, CreatureTemplate const& npc)
    {
        std::string text = npc.Name + (npc.SubName.empty() ? "" : " <" + npc.SubName + ">") + ", " + Levels(npc.minlevel, npc.maxlevel);
        if (*RankWord(npc.rank))
            text += std::string(" ") + RankWord(npc.rank);
        if (std::string const reaction = Reaction(owner, npc); !reaction.empty())
            text += ", " + reaction;
        if (std::string const roles = Roles(npc.npcflag); !roles.empty())
            text += "; " + roles;
        text += ".";
        std::vector<std::string> offers, takes;
        for (uint32 questId : sObjectMgr->GetCreatureQuestRelations(npc.Entry))
            if (Quest const* quest = sObjectMgr->GetQuestTemplate(questId))
                (owner.CanTakeQuest(quest, false) ? takes : offers).push_back(QuestName(*quest));
        if (!takes.empty())
            text += " Offers quests " + owner.GetName() + " can take now: " + Lookup::List(takes, 3) + ".";
        else if (!offers.empty())
            text += " Gives " + std::to_string(offers.size()) + " quests, none " + owner.GetName() + " can take now.";
        std::vector<std::string> turnIns;
        for (uint32 questId : sObjectMgr->GetCreatureQuestInvolvedRelations(npc.Entry))
            if (Quest const* quest = sObjectMgr->GetQuestTemplate(questId); quest && owner.GetQuestStatus(questId) == QUEST_STATUS_COMPLETE)
                turnIns.push_back(QuestName(*quest));
        if (!turnIns.empty())
            text += " " + owner.GetName() + " can turn in " + Lookup::List(turnIns, 3) + " here.";
        return text;
    }

    // A creature's better drops: quest items and uncommon or better, likeliest first.
    static void Notable(Job& job, QueryResult const& result)
    {
        std::vector<std::tuple<int, float, std::string>> drops;
        std::set<uint32> seen;
        if (result)
            do
            {
                Field* f = result->Fetch();
                uint32 const entry = f[0].GetUInt32();
                float const chance = f[1].GetFloat();
                ItemTemplate const* item = sObjectMgr->GetItemTemplate(entry);
                if (!item || !seen.insert(entry).second || (item->Quality < ITEM_QUALITY_UNCOMMON && chance >= 0.0f))
                    continue;
                std::string const note = chance < 0.0f ? "for a quest" : std::abs(chance) < 1.0f ? "under 1%" :
                    Lookup::Format("%.0f", std::abs(chance)) + "%";
                drops.push_back({chance < 0.0f ? 10 : int(item->Quality), std::abs(chance), item->Name1 + " (" + note + ")"});
            } while (result->NextRow());
        if (drops.empty())
            return;
        std::sort(drops.begin(), drops.end(), [](auto const& a, auto const& b)
        {
            return std::get<0>(a) != std::get<0>(b) ? std::get<0>(a) > std::get<0>(b) : std::get<1>(a) > std::get<1>(b);
        });
        std::vector<std::string> names;
        for (auto const& drop : drops)
            names.push_back(std::get<2>(drop));
        job.text += " Notable drops: " + Lookup::List(names, 4) + ".";
    }

    // ---- Quests -----------------------------------------------------------------------------------

    void QuestFacts(Job& job, Player& owner, std::string const& query)
    {
        std::vector<uint32> ids = Find(Data->quests, query, 16);
        if (ids.empty())
        {
            job.text = "No quest called " + Quoted(query) + " in this realm's data.";
            return;
        }
        auto const rank = [&](uint32 id)
        {
            Quest const* quest = sObjectMgr->GetQuestTemplate(id);
            if (owner.FindQuestSlot(id) < MAX_QUEST_LOG_SIZE)
                return 0;
            if (owner.CanTakeQuest(quest, false))
                return 1;
            if (owner.GetQuestRewardStatus(id))
                return 2;
            if (!quest->GetAllowableRaces() || (quest->GetAllowableRaces() & owner.GetRaceMask()))
                return 3;
            return 4;
        };
        uint32 best = ids.front();
        for (uint32 id : ids)
            if (rank(id) < rank(best))
                best = id;
        Quest const* quest = sObjectMgr->GetQuestTemplate(best);
        std::string text = Quoted(quest->GetLogTitle());
        std::vector<std::string> about;
        if (quest->GetQuestLevel() > 0)
            about.push_back("level " + std::to_string(quest->GetQuestLevel()));
        if (quest->GetMinLevel() > 1)
            about.push_back("needs level " + std::to_string(quest->GetMinLevel()));
        if (quest->GetZoneOrSort() > 0)
            about.push_back(AreaName(uint32(quest->GetZoneOrSort())));
        if (quest->IsDaily())
            about.push_back("daily");
        else if (quest->IsWeekly())
            about.push_back("weekly");
        if (quest->GetSuggestedPlayers() > 1)
            about.push_back("for a group of " + std::to_string(quest->GetSuggestedPlayers()));
        if (!about.empty())
            text += " (" + Join(about) + ")";
        text += ". Objectives: " + Progress(owner, *quest) + ".";
        if (quest->GetPrevQuestId() > 0)
            if (Quest const* previous = sObjectMgr->GetQuestTemplate(uint32(quest->GetPrevQuestId())))
                text += " Comes after " + Quoted(previous->GetLogTitle()) + ".";
        std::vector<std::string> rewards;
        for (uint32 item : quest->RewardChoiceItemId)
            if (ItemTemplate const* proto = item ? sObjectMgr->GetItemTemplate(item) : nullptr)
                rewards.push_back(proto->Name1 + " (" + InventoryName(proto->InventoryType) + ", item level " + std::to_string(proto->ItemLevel) + ")");
        std::string rewardText = rewards.empty() ? "" : "a choice of " + Lookup::List(rewards, 4);
        rewards.clear();
        for (uint32 item : quest->RewardItemId)
            if (ItemTemplate const* proto = item ? sObjectMgr->GetItemTemplate(item) : nullptr)
                rewards.push_back(proto->Name1);
        if (int32 const money = quest->GetRewOrReqMoney(&owner); money >= 10000)
            rewards.push_back(std::to_string(money / 10000) + " gold");
        for (uint32 i = 0; i < QUEST_REWARD_REPUTATIONS_COUNT; ++i)
            if (FactionEntry const* faction = quest->RewardFactionId[i] ? sFactionStore.LookupEntry(quest->RewardFactionId[i]) : nullptr)
                rewards.push_back(std::string(faction->name) + " reputation");
        if (!rewards.empty())
            rewardText += (rewardText.empty() ? "" : ", plus ") + Lookup::List(rewards, 4);
        if (!rewardText.empty())
            text += " Rewards: " + rewardText + ".";
        text += " " + Standing(owner, *quest) + ".";
        job.text = text;
        std::vector<uint32> people;
        uint32 starter = 0, ender = 0;
        if (auto it = Data->starters.find(best); it != Data->starters.end() && !it->second.empty())
            people.push_back(starter = it->second.front());
        auto const enders = sObjectMgr->GetCreatureQuestInvolvedRelationReverseBounds(best);
        if (enders.begin() != enders.end())
        {
            ender = enders.begin()->second;
            if (ender != starter)
                people.push_back(ender);
        }
        if (people.empty())
            return;
        Places(job, people, [starter, ender](Job& job, Player* owner, std::vector<Spot> const& spots)
        {
            auto const who = [&](uint32 entry)
            {
                CreatureTemplate const* npc = sObjectMgr->GetCreatureTemplate(entry);
                Spot const* spot = Nearest(spots, entry, owner);
                return npc ? npc->Name + (spot ? " " + Where(*spot, owner) : "") : std::string();
            };
            if (starter)
                job.text += " Given by " + who(starter) + ".";
            if (ender && ender != starter)
                job.text += " Turned in to " + who(ender) + ".";
            else if (ender)
                job.text += " Turned in to the same person.";
        });
    }

    // ---- Zones ------------------------------------------------------------------------------------

    void ZoneFacts(Job& job, Player& owner, std::string const& query)
    {
        std::vector<uint32> ids = Find(Areas, query, 32);
        if (ids.empty())
        {
            job.text = "No zone or place called " + Quoted(query) + " in this realm's data.";
            return;
        }
        // Zones before places inside them; the owner's continent first.
        auto const rank = [&](uint32 id)
        {
            AreaTableEntry const* area = sAreaTableStore.LookupEntry(id);
            return (area->ParentAreaID ? 2 : 0) + (area->mapid == owner.GetMapId() ? 0 : 1);
        };
        std::stable_sort(ids.begin(), ids.end(), [&](uint32 a, uint32 b) { return rank(a) < rank(b); });
        AreaTableEntry const* area = sAreaTableStore.LookupEntry(ids.front());
        uint32 zone = area->ParentAreaID ? area->ParentAreaID : area->ID;
        std::string text;
        if (area->ParentAreaID)
            text = std::string(area->area_name) + " is a place in " + AreaName(zone) + ". ";
        text += AreaName(zone) + " (" + MapName(area->mapid) + ")";
        std::vector<int32> levels;
        uint32 canTake = 0, done = 0, total = 0;
        if (auto it = Data->zoneQuests.find(int32(zone)); it != Data->zoneQuests.end())
            for (uint32 questId : it->second)
            {
                Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
                if (!quest || quest->IsDailyOrWeekly() || quest->IsRepeatable())
                    continue;
                if (quest->GetAllowableRaces() && !(quest->GetAllowableRaces() & owner.GetRaceMask()))
                    continue;
                ++total;
                levels.push_back(quest->GetQuestLevel());
                if (owner.GetQuestRewardStatus(questId))
                    ++done;
                else if (owner.CanTakeQuest(quest, false))
                    ++canTake;
            }
        std::string const band = Lookup::LevelBand(levels);
        if (!band.empty())
            text += ": most of its " + std::to_string(total) + " quests for " + owner.GetName() + "'s side are level " + band +
                "; " + owner.GetName() + " has done " + std::to_string(done) + " and can take " + std::to_string(canTake) + " now.";
        else
            text += ": no quests for " + owner.GetName() + "'s side in this realm's data.";
        if (owner.GetZoneId() == zone)
            text += " " + owner.GetName() + " is there now.";
        job.text = text;
    }

    // ---- The owner's own state --------------------------------------------------------------------

    struct Logged
    {
        Quest const* quest = nullptr;
        QuestStatus status = QUEST_STATUS_NONE;
        uint32 ender = 0;
    };

    static std::vector<Logged> Log(Player& owner)
    {
        std::vector<Logged> log;
        for (uint16 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
            if (uint32 const id = owner.GetQuestSlotQuestId(slot))
                if (Quest const* quest = sObjectMgr->GetQuestTemplate(id))
                {
                    Logged entry{quest, owner.GetQuestStatus(id), 0};
                    auto const enders = sObjectMgr->GetCreatureQuestInvolvedRelationReverseBounds(id);
                    if (enders.begin() != enders.end())
                        entry.ender = enders.begin()->second;
                    log.push_back(entry);
                }
        return log;
    }

    // Quests ready to turn in, nearest first: "Title to NPC in Area, Zone (x, y), about 100 yards west of you".
    static std::vector<std::string> TurnIns(std::vector<Logged> const& log, std::vector<Spot> const& spots, Player* owner)
    {
        std::vector<std::pair<double, std::string>> ready;
        for (Logged const& entry : log)
        {
            if (entry.status != QUEST_STATUS_COMPLETE)
                continue;
            CreatureTemplate const* npc = entry.ender ? sObjectMgr->GetCreatureTemplate(entry.ender) : nullptr;
            Spot const* spot = npc ? Nearest(spots, entry.ender, owner) : nullptr;
            double const distance = spot && owner && owner->GetMapId() == spot->map ?
                std::hypot(double(spot->x - owner->GetPositionX()), double(spot->y - owner->GetPositionY())) : 1e9;
            ready.push_back({distance, QuestName(*entry.quest) + (npc ? " to " + npc->Name + (spot ? " " + Where(*spot, owner) : "") : "")});
        }
        std::sort(ready.begin(), ready.end());
        std::vector<std::string> lines;
        for (auto const& [distance, line] : ready)
            lines.push_back(line);
        return lines;
    }

    static std::vector<uint32> Enders(std::vector<Logged> const& log)
    {
        std::vector<uint32> enders;
        for (Logged const& entry : log)
            if (entry.status == QUEST_STATUS_COMPLETE && entry.ender &&
                std::find(enders.begin(), enders.end(), entry.ender) == enders.end())
                enders.push_back(entry.ender);
        return enders;
    }

    void QuestLog(Job& job, Player& owner)
    {
        std::vector<Logged> const log = Log(owner);
        if (log.empty())
        {
            job.text = owner.GetName() + "'s quest log is empty.";
            return;
        }
        std::vector<std::string> going, failed;
        for (Logged const& entry : log)
            if (entry.status == QUEST_STATUS_FAILED)
                failed.push_back(QuestName(*entry.quest));
            else if (entry.status != QUEST_STATUS_COMPLETE)
            {
                std::string line = QuestName(*entry.quest);
                if (entry.quest->GetZoneOrSort() > 0 && uint32(entry.quest->GetZoneOrSort()) != owner.GetZoneId())
                    line += " in " + AreaName(uint32(entry.quest->GetZoneOrSort()));
                going.push_back(line + ": " + Progress(owner, *entry.quest));
            }
        job.text = owner.GetName() + "'s quest log has " + std::to_string(log.size()) + " quests.";
        if (!going.empty())
            job.text += " In progress: " + Lookup::List(going, 6) + ".";
        if (!failed.empty())
            job.text += " Failed: " + Lookup::List(failed, 3) + ".";
        Places(job, Enders(log), [log](Job& job, Player* owner, std::vector<Spot> const& spots)
        {
            std::vector<std::string> const ready = TurnIns(log, spots, owner);
            if (!ready.empty())
                job.text += " Ready to turn in: " + Lookup::List(ready, 4) + ".";
        });
    }

    void NextSteps(Job& job, Player& owner)
    {
        uint32 const level = owner.GetLevel();
        std::vector<Logged> const log = Log(owner);
        uint32 inZone = 0;
        for (Logged const& entry : log)
            if (entry.status == QUEST_STATUS_INCOMPLETE && entry.quest->GetZoneOrSort() > 0 &&
                uint32(entry.quest->GetZoneOrSort()) == owner.GetZoneId())
                ++inZone;
        // Quests the owner can take now, near their level.
        std::vector<Quest const*> open;
        std::map<int32, uint32> zones;
        for (auto const& [id, quest] : sObjectMgr->GetQuestTemplates())
        {
            int32 const questLevel = quest->GetQuestLevel();
            if (questLevel > 0 && (questLevel + 3 < int32(level) || questLevel > int32(level) + 2))
                continue;
            if (questLevel <= 0 && (quest->GetMinLevel() > int32(level) || quest->GetMinLevel() + 5 < int32(level)))
                continue;
            if (quest->IsDailyOrWeekly() || quest->IsRepeatable() || quest->IsSeasonal())
                continue;
            if (quest->GetAllowableRaces() && !(quest->GetAllowableRaces() & owner.GetRaceMask()))
                continue;
            if (!Data->starters.count(id) || owner.GetQuestRewardStatus(id) || owner.FindQuestSlot(id) < MAX_QUEST_LOG_SIZE ||
                !owner.CanTakeQuest(quest, false))
                continue;
            open.push_back(quest);
            if (quest->GetZoneOrSort() > 0)
                ++zones[quest->GetZoneOrSort()];
        }
        std::vector<std::pair<uint32, int32>> ranked;
        for (auto const& [zone, count] : zones)
            ranked.push_back({count, zone});
        std::sort(ranked.rbegin(), ranked.rend());
        std::vector<std::string> zoneLines;
        for (auto const& [count, zone] : ranked)
            if (zoneLines.size() < 3)
                zoneLines.push_back(AreaName(uint32(zone)) + " (" + std::to_string(count) + ")");
        // Dungeons for the owner's level.
        std::vector<std::pair<int32, std::string>> dungeons;
        for (uint32 i = 0; i < sLFGDungeonStore.GetNumRows(); ++i)
        {
            LFGDungeonEntry const* dungeon = sLFGDungeonStore.LookupEntry(i);
            if (!dungeon || dungeon->TypeID != lfg::LFG_TYPE_DUNGEON || dungeon->scenario || dungeon->minlevel > level ||
                dungeon->maxlevel < level || !dungeon->name || !*dungeon->name)
                continue;
            if (dungeon->faction >= 0 && dungeon->faction != (owner.GetTeam() == ALLIANCE ? 1 : 0))
                continue;
            bool const heroic = dungeon->DifficultyID == DUNGEON_DIFFICULTY_HEROIC;
            int32 const middle = int32(dungeon->recminlevel + dungeon->recmaxlevel) / 2;
            dungeons.push_back({std::abs(middle - int32(level)) + (heroic ? 1 : 0), std::string(dungeon->name) + (heroic ? " (heroic)" : "") +
                (dungeon->recminlevel ? " (best at " + std::to_string(dungeon->recminlevel) + "-" + std::to_string(dungeon->recmaxlevel) + ")" : "")});
        }
        std::sort(dungeons.begin(), dungeons.end());
        std::vector<std::string> dungeonLines;
        for (auto const& [score, name] : dungeons)
            if (dungeonLines.size() < 4 && std::find(dungeonLines.begin(), dungeonLines.end(), name) == dungeonLines.end())
                dungeonLines.push_back(name);
        job.text = "For " + owner.GetName() + " (level " + std::to_string(level) + ", in " + AreaName(owner.GetZoneId()) + "):";
        if (inZone)
            job.text += " " + std::to_string(inZone) + (inZone == 1 ? " quest" : " quests") + " in progress here.";
        if (!zoneLines.empty())
            job.text += " Zones with quests to take at this level: " + Lookup::List(zoneLines, 3) + ".";
        else
            job.text += " No new quests near this level in this realm's data.";
        if (!dungeonLines.empty())
            job.text += " Dungeons for this level: " + Lookup::List(dungeonLines, 4) + ".";
        // Starters on this map, for the nearest open quests and the turn-ins.
        std::vector<uint32> people = Enders(log);
        for (Quest const* quest : open)
            if (people.size() < 300)
                for (uint32 entry : Data->starters[quest->GetQuestId()])
                    if (std::find(people.begin(), people.end(), entry) == people.end())
                        people.push_back(entry);
        uint32 const map = owner.GetMapId();
        Places(job, people, [this, log, open](Job& job, Player* owner, std::vector<Spot> const& spots)
        {
            std::vector<std::string> const ready = TurnIns(log, spots, owner);
            if (!ready.empty())
                job.text += " Ready to turn in: " + Lookup::List(ready, 3) + ".";
            if (!owner)
                return;
            std::vector<std::tuple<double, std::string>> near;
            for (Quest const* quest : open)
            {
                Spot const* best = nullptr;
                double bestDistance = 1e9;
                for (uint32 entry : Data->starters[quest->GetQuestId()])
                    if (Spot const* spot = Nearest(spots, entry, owner))
                    {
                        double const distance = std::hypot(double(spot->x - owner->GetPositionX()), double(spot->y - owner->GetPositionY()));
                        if (distance < bestDistance)
                        {
                            best = spot;
                            bestDistance = distance;
                        }
                    }
                if (best && bestDistance < 3000.0)
                {
                    CreatureTemplate const* npc = sObjectMgr->GetCreatureTemplate(best->entry);
                    near.push_back({bestDistance, QuestName(*quest) + " from " + (npc ? npc->Name : "someone") + " " + Where(*best, owner)});
                }
            }
            std::sort(near.begin(), near.end());
            std::vector<std::string> lines;
            for (auto const& [distance, line] : near)
                lines.push_back(line);
            if (!lines.empty())
                job.text += " Nearest quests to take: " + Lookup::List(lines, 3) + ".";
        }, map);
    }

    // The companion itself: level, specialization, the class spells in its spellbook and its gear level.
    void Self(Job& job, Player& owner)
    {
        Player* bot = nullptr;
        if (auto const pair = Companions.Pairing(owner.GetGUID()))
            bot = Runtime::Managed(owner, pair->binding.bot);
        if (!bot)
        {
            job.text = "You are not with " + owner.GetName() + " right now, so your own spellbook cannot be read.";
            return;
        }
        ChrRacesEntry const* race = sChrRacesStore.LookupEntry(bot->GetRace());
        std::string text = "You are a level " + std::to_string(bot->GetLevel()) + " " + (race && race->name ? race->name : "") + " " +
            ClassName(bot->GetClass());
        ChrSpecializationEntry const* spec = bot->GetSpecialization() != SPEC_NONE ?
            sChrSpecializationStore.LookupEntry(uint32(bot->GetSpecialization())) : nullptr;
        text += spec && spec->Name ? std::string(", ") + spec->Name + " specialization" :
            bot->GetLevel() < 10 ? ", no specialization yet (it comes at level 10)" : ", no specialization chosen";
        text += ", average item level " + std::to_string(int32(bot->GetAverageItemLevel() + 0.5f)) + ".";
        text += " " + Wielding(*bot);
        std::vector<std::string> wornNames;
        for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
            if (slot != EQUIPMENT_SLOT_MAINHAND && slot != EQUIPMENT_SLOT_OFFHAND && slot != EQUIPMENT_SLOT_BODY &&
                slot != EQUIPMENT_SLOT_TABARD)
                if (Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
                    wornNames.push_back(std::string(SlotName(slot)) + " " + Quoted(item->GetTemplate()->Name1));
        text += wornNames.empty() ? " No other gear worn." : " Also worn: " + Lookup::List(wornNames, 16) + ".";
        std::vector<std::pair<uint32, std::string>> known;
        std::set<std::string> seen;
        // The current specialization's own spells (Shield Slam, Revenge...) have no class skill line.
        std::set<uint32> specSpells;
        if (bot->GetSpecialization() != SPEC_NONE)
            if (auto const* spells = sDBCManager.GetSpecializationSpells(uint32(bot->GetSpecialization())))
                for (SpecializationSpellsEntry const* entry : *spells)
                    specSpells.insert(entry->SpellID);
        for (auto const& [id, learned] : bot->GetSpellMap())
        {
            if (!learned || learned->state == PLAYERSPELL_REMOVED || !learned->active || learned->disabled)
                continue;
            SpellInfo const* spell = sSpellMgr->GetSpellInfo(id);
            bool const fromSpec = specSpells.count(id) != 0;
            if (!spell || spell->IsPassive() || spell->HasAttribute(SPELL_ATTR0_HIDDEN_CLIENTSIDE) ||
                (!fromSpec && FamilyClass(spell->SpellFamilyName) != bot->GetClass()) || !spell->SpellName || !*spell->SpellName)
                continue;
            // Trained class spells (a skill line ability), specialization spells and chosen talents; not spells lent by
            // others (Symbiosis).
            auto const skills = sSpellMgr->GetSkillLineAbilityMapBounds(id);
            bool const talent = bot->HasTalent(id, bot->GetActiveSpec());
            if (skills.first == skills.second && !talent && !fromSpec)
                continue;
            // The druid's Symbiosis leaves a same-named marker spell in other classes' spellbooks.
            if (std::string_view(spell->SpellName) == "Symbiosis")
                continue;
            if (!seen.insert(spell->SpellName).second)
                continue;
            uint32 const level = spell->SpellLevel ? spell->SpellLevel : spell->BaseLevel;
            known.emplace_back(level ? level : 999, spell->SpellName);
        }
        std::sort(known.begin(), known.end());
        if (known.empty())
            text += " Your spellbook has no class abilities yet.";
        else
        {
            text += " The class abilities in your spellbook (" + std::to_string(known.size()) + "), by level, talents last:";
            std::string list;
            for (auto const& [level, name] : known)
            {
                std::string const next = (list.empty() ? " " : ", ") + name;
                if (text.size() + list.size() + next.size() > 1400)
                {
                    list += ", and more";
                    break;
                }
                list += next;
            }
            text += list + ". Nothing else: abilities not listed are not yours yet.";
        }
        job.text = text;
    }

    // ---- Actions (Act.h) --------------------------------------------------------------------------

    static int64 SteadyMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }

    struct ClassSpec
    {
        unsigned tab = 0;
        std::string name;
        Roles::Role role = Roles::Role::Any;
        uint32 id = 0;
    };

    static std::vector<ClassSpec> SpecsOf(uint8 cls)
    {
        std::vector<ClassSpec> specs;
        for (uint32 i = 0; i < sChrSpecializationStore.GetNumRows(); ++i)
        {
            ChrSpecializationEntry const* spec = sChrSpecializationStore.LookupEntry(i);
            if (spec && spec->classId == cls && spec->TabPage < PlayerbotAIConfig::MAX_SPECNO && spec->Name && *spec->Name)
                specs.push_back({spec->TabPage, spec->Name, Roles::Role(Player::GetRoleForGroup(spec->Id)), spec->Id});
        }
        std::sort(specs.begin(), specs.end(), [](ClassSpec const& a, ClassSpec const& b) { return a.tab < b.tab; });
        return specs;
    }

    static std::string WeaponKind(ItemTemplate const& proto)
    {
        if (proto.Class == ITEM_CLASS_ARMOR)
            return proto.InventoryType == INVTYPE_SHIELD ? "shield" : "off-hand item";
        static char const* const names[] = {"axe", "two-handed axe", "bow", "gun", "mace", "two-handed mace", "polearm", "sword",
            "two-handed sword", "weapon", "staff", "weapon", "weapon", "fist weapon", "weapon", "dagger", "thrown weapon", "spear",
            "crossbow", "wand", "fishing pole"};
        return proto.SubClass < 21 ? names[proto.SubClass] : "weapon";
    }

    static std::string Held(Item const* item)
    {
        ItemTemplate const* proto = item->GetTemplate();
        return Quoted(proto->Name1) + " (" + WeaponKind(*proto) + ", item level " + std::to_string(proto->ItemLevel) + ")";
    }

    static std::string Wielding(Player& bot)
    {
        Item* mh = bot.GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_MAINHAND);
        Item* oh = bot.GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND);
        if (!mh && !oh)
            return "You hold no weapon.";
        std::string text = "In your hands: ";
        text += mh ? "main hand " + Held(mh) : "main hand empty";
        text += oh ? ", off hand " + Held(oh) : ", off hand empty";
        return text + ".";
    }

    // The level from which a specialization's passives let it dual wield, and give Titan's Grip (0: never).
    static std::pair<uint32, uint32> WeaponLevels(uint32 specId)
    {
        uint32 dual = 0, grip = 0;
        if (auto const* spells = sDBCManager.GetSpecializationSpells(specId))
            for (SpecializationSpellsEntry const* entry : *spells)
                if (SpellInfo const* spell = sSpellMgr->GetSpellInfo(entry->SpellID))
                    for (uint8 i = 0; i < MAX_SPELL_EFFECTS; ++i)
                    {
                        uint32 const level = std::max<uint32>(spell->SpellLevel, 1);
                        if (spell->Effects[i].Effect == SPELL_EFFECT_DUAL_WIELD && (!dual || level < dual))
                            dual = level;
                        else if (spell->Effects[i].Effect == SPELL_EFFECT_TITAN_GRIP && (!grip || level < grip))
                            grip = level;
                    }
        return {dual, grip};
    }

    struct SpecSet
    {
        ClassSpec spec;
        float score = 0.0f;
        CollectorType kind = CollectorType::MELEE_DMG;
        std::string weapons;
        std::vector<std::string> swaps;
        bool shield = false;
        std::string weaponNote;
        std::vector<Item*> chosen; // the items of this set
    };

    // The best set the companion could wear from what it wears and carries, scored with `spec`'s stat
    // weights and weapon rules (playerbots' StatsWeightCalculator, as bots pick gear).
    static SpecSet BestSet(Player& bot, ClassSpec const& spec, std::vector<Item*> const& items)
    {
        SpecSet set;
        set.spec = spec;
        StatsWeightCalculator weights(&bot, Specializations(spec.id));
        set.kind = weights.Kind();
        auto const score = [&](Item* item, uint8 slot)
        {
            return weights.CalculateItem(item->GetEntry(), item->GetItemRandomPropertyId(), slot);
        };
        auto const worn = [&](Item* item) { return item->GetBagSlot() == INVENTORY_SLOT_BAG_0 && item->GetSlot() < EQUIPMENT_SLOT_END; };
        auto const swap = [&](Item* item, uint8 slot)
        {
            if (!worn(item) || item->GetSlot() != slot)
                set.swaps.push_back(std::string(SlotName(slot)) + " " + Quoted(item->GetTemplate()->Name1));
        };
        // Armour, jewellery, cloak: the best one per slot (two for rings and trinkets).
        static std::pair<uint32, uint8> const kinds[] = {{INVTYPE_HEAD, EQUIPMENT_SLOT_HEAD}, {INVTYPE_NECK, EQUIPMENT_SLOT_NECK},
            {INVTYPE_SHOULDERS, EQUIPMENT_SLOT_SHOULDERS}, {INVTYPE_CHEST, EQUIPMENT_SLOT_CHEST}, {INVTYPE_ROBE, EQUIPMENT_SLOT_CHEST},
            {INVTYPE_WAIST, EQUIPMENT_SLOT_WAIST}, {INVTYPE_LEGS, EQUIPMENT_SLOT_LEGS}, {INVTYPE_FEET, EQUIPMENT_SLOT_FEET},
            {INVTYPE_WRISTS, EQUIPMENT_SLOT_WRISTS}, {INVTYPE_HANDS, EQUIPMENT_SLOT_HANDS}, {INVTYPE_CLOAK, EQUIPMENT_SLOT_BACK},
            {INVTYPE_FINGER, EQUIPMENT_SLOT_FINGER1}, {INVTYPE_TRINKET, EQUIPMENT_SLOT_TRINKET1}};
        std::map<uint8, std::vector<std::pair<float, Item*>>> bySlot;
        for (Item* item : items)
            for (auto const& [type, slot] : kinds)
                if (item->GetTemplate()->InventoryType == type)
                    bySlot[slot].push_back({score(item, slot), item});
        for (auto& [slot, list] : bySlot)
        {
            std::sort(list.begin(), list.end(), [](auto const& a, auto const& b) { return a.first > b.first; });
            bool const pair = slot == EQUIPMENT_SLOT_FINGER1 || slot == EQUIPMENT_SLOT_TRINKET1;
            for (std::size_t i = 0; i < list.size() && i < (pair ? 2u : 1u); ++i)
            {
                set.score += std::max(list[i].first, 0.0f);
                set.chosen.push_back(list[i].second);
                uint8 const at = uint8(slot + i);
                if (!worn(list[i].second) || (list[i].second->GetSlot() != slot && list[i].second->GetSlot() != slot + 1))
                    set.swaps.push_back(std::string(SlotName(at)) + " " + Quoted(list[i].second->GetTemplate()->Name1));
            }
        }
        // Weapons: every main hand with every fitting off hand (or none), by this spec's dual wield and Titan's Grip.
        auto const mainHand = [](uint32 t)
        {
            return t == INVTYPE_WEAPON || t == INVTYPE_WEAPONMAINHAND || t == INVTYPE_2HWEAPON || t == INVTYPE_RANGED ||
                t == INVTYPE_RANGEDRIGHT;
        };
        auto const twoHand = [](uint32 t) { return t == INVTYPE_2HWEAPON || t == INVTYPE_RANGED || t == INVTYPE_RANGEDRIGHT; };
        // Shields: tanks, and the casters and healers who carry one (shamans but Enhancement, Holy paladins).
        uint8 const cls = bot.GetClass();
        bool const shieldOk = spec.role == Roles::Role::Tank || (cls == CLASS_SHAMAN && spec.id != SPEC_SHAMAN_ENHANCEMENT) ||
            (cls == CLASS_PALADIN && spec.id == SPEC_PALADIN_HOLY);
        float best = -1.0f;
        Item* bestMh = nullptr;
        Item* bestOh = nullptr;
        for (Item* mh : items)
        {
            uint32 const mt = mh->GetTemplate()->InventoryType;
            if (!mainHand(mt))
                continue;
            float const ms = std::max(score(mh, EQUIPMENT_SLOT_MAINHAND), 0.0f);
            if (ms > best)
            {
                best = ms;
                bestMh = mh;
                bestOh = nullptr;
            }
            if (twoHand(mt) && !(mt == INVTYPE_2HWEAPON && weights.TitanGrip()))
                continue;
            for (Item* oh : items)
            {
                if (oh == mh)
                    continue;
                uint32 const ot = oh->GetTemplate()->InventoryType;
                bool const fits = (ot == INVTYPE_SHIELD && shieldOk) || ot == INVTYPE_HOLDABLE ||
                    ((ot == INVTYPE_WEAPON || ot == INVTYPE_WEAPONOFFHAND) && weights.DualWield()) ||
                    (ot == INVTYPE_2HWEAPON && weights.TitanGrip());
                // Titan's Grip holds a second two-hander only beside a two-hander; a one-hander's partner is not a two-hander.
                if (!fits || (mt == INVTYPE_2HWEAPON && ot != INVTYPE_2HWEAPON) || (mt != INVTYPE_2HWEAPON && ot == INVTYPE_2HWEAPON))
                    continue;
                float const total = ms + std::max(score(oh, EQUIPMENT_SLOT_OFFHAND), 0.0f);
                if (total > best)
                {
                    best = total;
                    bestMh = mh;
                    bestOh = oh;
                }
            }
        }
        if (bestMh)
        {
            set.score += best;
            set.chosen.push_back(bestMh);
            if (bestOh)
                set.chosen.push_back(bestOh);
            set.weapons = "main hand " + Held(bestMh) + (bestOh ? ", off hand " + Held(bestOh) : std::string());
            if (bestOh && bestOh->GetTemplate()->Class == ITEM_CLASS_WEAPON)
                set.weapons += " (both weapons' stats count, so it scores high)";
            swap(bestMh, EQUIPMENT_SLOT_MAINHAND);
            if (bestOh)
                swap(bestOh, EQUIPMENT_SLOT_OFFHAND);
            set.shield = bestOh && bestOh->GetTemplate()->InventoryType == INVTYPE_SHIELD;
        }
        auto const [dual, grip] = WeaponLevels(spec.id);
        if (grip)
            set.weaponNote = bot.GetLevel() >= grip ? "Titan's Grip: two two-handers" :
                "Titan's Grip only from level " + std::to_string(grip);
        if (dual && !(grip && bot.GetLevel() >= grip))
            set.weaponNote += std::string(set.weaponNote.empty() ? "" : "; ") +
                (bot.GetLevel() >= dual ? "dual wields" : "dual wields only from level " + std::to_string(dual));
        return set;
    }

    void SpecFit(Job& job, Player& owner)
    {
        Player* bot = nullptr;
        if (auto const pair = Companions.Pairing(owner.GetGUID()))
            bot = Runtime::Managed(owner, pair->binding.bot);
        if (!bot)
        {
            job.text = "You are not with " + owner.GetName() + " right now, so your gear cannot be weighed.";
            return;
        }
        if (bot->GetLevel() < Roles::SpecLevel)
        {
            job.text = "You are level " + std::to_string(bot->GetLevel()) + "; a specialization comes at level " +
                std::to_string(Roles::SpecLevel) + ".";
            return;
        }
        std::vector<Item*> items;
        for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
            if (Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
                items.push_back(item);
        for (Item* item : Carried(*bot))
            if (item->GetTemplate()->InventoryType != INVTYPE_NON_EQUIP && !item->IsBag() && Usable(*bot, item))
                items.push_back(item);
        std::vector<SpecSet> sets;
        for (ClassSpec const& spec : SpecsOf(bot->GetClass()))
            sets.push_back(BestSet(*bot, spec, items));
        std::string text = "Your gear (worn and in your bags) weighed for each specialization, using the best set each could wear "
            "from it. A score compares only with specializations of the same kind (marked by the same letter).";
        std::map<int, float> top;
        for (SpecSet const& set : sets)
            top[set.kind] = std::max(top[set.kind], set.score);
        std::map<int, char> letters;
        for (SpecSet const& set : sets)
        {
            if (!letters.count(set.kind))
                letters[set.kind] = char('A' + letters.size());
            bool const now = uint32(bot->GetSpecialization()) == set.spec.id;
            text += " " + set.spec.name + " (" + Roles::RoleName(set.spec.role) + (now ? ", yours now" : "") + "): ";
            float const best = top[set.kind];
            text += std::string(1, letters[set.kind]) + " " +
                (best > 0.0f ? std::to_string(std::lround(set.score * 100.0f / best)) + "%" : std::string("no score"));
            text += set.weapons.empty() ? ", no weapon fits" : ", " + set.weapons;
            if (set.spec.role == Roles::Role::Tank && !set.shield &&
                (bot->GetClass() == CLASS_WARRIOR || bot->GetClass() == CLASS_PALADIN))
                text += ", but no shield to hold";
            if (!set.weaponNote.empty())
                text += " (" + set.weaponNote + ")";
            if (!set.swaps.empty() && !now)
                text += "; would change " + Lookup::List(set.swaps, 4);
            else if (!set.swaps.empty())
                text += "; better from your bags: " + Lookup::List(set.swaps, 4);
            text += ".";
        }
        text += " This weighs item stats only; it says nothing about how well you fight in each, and a specialization switch "
            "resets talents and glyphs.";
        job.text = text;
    }

    static std::string SpecList(std::vector<ClassSpec> const& specs)
    {
        std::vector<std::string> names;
        for (auto const& spec : specs)
            names.push_back(spec.name + " (" + Roles::RoleName(spec.role) + ")");
        return Lookup::List(names, 4);
    }

    static std::string Busy(Player& bot)
    {
        if (!bot.IsAlive())
            return "Not now: you are dead.";
        if (bot.IsInCombat())
            return "Not now: you are fighting. Ask again once the fight is over.";
        return "Not now: you are on the move. Ask again once you have arrived.";
    }

    std::string DoAction(Lookup::Ask ask, Player& owner, Player& bot, Binding const& binding, std::string const& query, uint64 chat)
    {
        switch (ask)
        {
            case Lookup::Ask::Bags: return Bags(bot);
            case Lookup::Ask::Respec: case Lookup::Ask::RespecConfirmed:
                return Respec(owner, bot, binding, query, chat, ask == Lookup::Ask::RespecConfirmed);
            case Lookup::Ask::Equip: case Lookup::Ask::EquipConfirmed:
                return Equip(owner, bot, query, chat, ask == Lookup::Ask::EquipConfirmed);
            case Lookup::Ask::Unequip: return Unequip(bot, query);
            case Lookup::Ask::Sell: case Lookup::Ask::SellConfirmed:
                return SellAt(owner, bot, query, chat, ask == Lookup::Ask::SellConfirmed);
            case Lookup::Ask::Repair: return RepairAt(owner, bot);
            default: return "Not an action.";
        }
    }

    // Remember what the companion asks its owner to confirm, and what to say about it.
    std::string AskFirst(Player& owner, Player& bot, std::string const& kind, std::string const& target, uint64 chat,
        std::string const& what, std::string const& call)
    {
        auto const it = Asks.find(bot.GetGUID().GetCounter());
        bool const pending = it != Asks.end() && it->second.kind == kind && it->second.target == target && it->second.chat == chat;
        Asks[bot.GetGUID().GetCounter()] = {kind, target, chat, SteadyMs()};
        return std::string(pending ? "Not done: " + owner.GetName() + " has not answered yet. " : "Not done yet: ") + what +
            " Ask " + owner.GetName() + " whether to go ahead. Only after they say yes in a later message, call companion_action " +
            call + " with confirm true.";
    }

    std::string Respec(Player& owner, Player& bot, Binding const& binding, std::string const& query, uint64 chat, bool confirmed)
    {
        std::string const cls = ClassName(bot.GetClass());
        if (bot.GetLevel() < Roles::SpecLevel)
            return "You cannot choose a specialization before level " + std::to_string(Roles::SpecLevel) + "; you are level " +
                std::to_string(bot.GetLevel()) + ".";
        std::vector<ClassSpec> const specs = SpecsOf(bot.GetClass());
        std::vector<std::string> names;
        for (auto const& spec : specs)
            names.push_back(spec.name);
        int at = Act::MatchName(names, query);
        if (at == -1)
            if (int const word = Act::RoleWord(query))
            {
                std::vector<int> fit;
                for (std::size_t i = 0; i < specs.size(); ++i)
                    if (int(specs[i].role) == word)
                        fit.push_back(int(i));
                if (fit.empty())
                    return "A " + cls + " cannot be a " + Roles::RoleName(Roles::Role(word)) + ". Your specializations: " +
                        SpecList(specs) + ".";
                if (fit.size() > 1)
                {
                    std::vector<std::string> options;
                    for (int i : fit)
                        options.push_back(specs[i].name);
                    return "Which one? A " + cls + " can be a " + Roles::RoleName(Roles::Role(word)) + " as " +
                        Lookup::List(options, 4) + ". Ask " + owner.GetName() + " which.";
                }
                at = fit.front();
            }
        if (at == -2)
            return "Which one? Your specializations: " + SpecList(specs) + ". Ask " + owner.GetName() + " which.";
        if (at < 0)
            return "A " + cls + " has no specialization called " + Quoted(query) + ". Yours: " + SpecList(specs) + ".";
        ClassSpec const& want = specs[at];
        ChrSpecializationEntry const* current = bot.GetSpecialization() != SPEC_NONE ?
            sChrSpecializationStore.LookupEntry(uint32(bot.GetSpecialization())) : nullptr;
        if (current && current->TabPage == want.tab)
            return "Nothing to do: you already play " + want.name + ".";
        if (!Runtime::Ready(bot))
            return Busy(bot);
        Roles::Role const chosen = Companions.ChosenRole(owner.GetGUID());
        bool const roleMoves = chosen != Roles::Role::Any && chosen != want.role;
        std::string const target = Lookup::Key(want.name);
        auto const asked = Asks.find(bot.GetGUID().GetCounter());
        if (!confirmed || !Act::Confirms(asked == Asks.end() ? std::nullopt : std::optional<Act::Asked>(asked->second), "respec",
            target, chat, SteadyMs()))
            return AskFirst(owner, bot, "respec", target, chat, "switching to " + want.name + " (" + Roles::RoleName(want.role) +
                ") resets your talents and glyphs" + (roleMoves ? std::string(", and your role changes from ") +
                Roles::RoleName(chosen) + " to " + Roles::RoleName(want.role) : std::string()) + ".", "respec " + want.name);
        Asks.erase(bot.GetGUID().GetCounter());
        bool roleChanged = false;
        std::string const failed = Companions.SwitchSpec(owner, bot, binding, want.tab, roleChanged);
        if (!failed.empty())
            return "Not done: " + failed;
        std::vector<std::string> const filled = FillEmpty(bot);
        return "Done: you now play " + want.name + " (" + Roles::RoleName(want.role) + "). Your talents and glyphs were chosen again "
            "for it." + (roleChanged ? std::string(" Your role is ") + Roles::RoleName(want.role) + " now." : std::string()) +
            (filled.empty() ? "" : " You also put on " + Lookup::List(filled, 4) + " from your bags.");
    }

    // After a specialization change some gear may come off (a second two-hander without Titan's Grip). Put
    // carried gear into slots that are empty now; never swap out what is worn.
    static std::vector<std::string> FillEmpty(Player& bot)
    {
        std::vector<std::string> filled;
        for (Item* item : Carried(bot))
        {
            ItemTemplate const* proto = item->GetTemplate();
            uint16 dest = 0;
            if (proto->InventoryType == INVTYPE_NON_EQUIP || item->IsBag() || !Usable(bot, item) ||
                bot.CanEquipItem(NULL_SLOT, dest, item, false) != EQUIP_ERR_OK || bot.GetItemByPos(dest))
                continue;
            WorldPacket packet(CMSG_AUTOEQUIP_ITEM, 2);
            packet << uint8(item->GetSlot()) << uint8(item->GetBagSlot());
            bot.GetSession()->HandleAutoEquipItemOpcode(packet);
            if (bot.GetItemByPos(dest) == item)
                filled.push_back(Quoted(proto->Name1));
        }
        if (!filled.empty())
            bot.SaveToDB(false);
        return filled;
    }

    // Items in the companion's backpack and bags (not worn, not the bags themselves).
    static std::vector<Item*> Carried(Player& bot)
    {
        std::vector<Item*> items;
        for (uint8 i = INVENTORY_SLOT_ITEM_START; i < INVENTORY_SLOT_ITEM_END; ++i)
            if (Item* item = bot.GetItemByPos(INVENTORY_SLOT_BAG_0, i))
                items.push_back(item);
        for (uint8 i = INVENTORY_SLOT_BAG_START; i < INVENTORY_SLOT_BAG_END; ++i)
            if (Bag* bag = bot.GetBagByPos(i))
                for (uint32 j = 0; j < bag->GetBagSize(); ++j)
                    if (Item* item = bag->GetItemByPos(uint8(j)))
                        items.push_back(item);
        return items;
    }

    // The best name match among `items`: one item, or several names to choose from.
    static Item* Pick(std::vector<Item*> const& items, std::string const& query, std::vector<std::string>& choices)
    {
        std::vector<std::string> const words = Lookup::Words(query);
        std::optional<uint32> best;
        std::vector<Item*> found;
        for (Item* item : items)
            if (auto const score = Lookup::Score(words, item->GetTemplate()->Name1))
            {
                if (!best || *score < *best)
                {
                    best = score;
                    found.clear();
                }
                if (*score == *best)
                    found.push_back(item);
            }
        for (Item* item : found)
            if (std::find(choices.begin(), choices.end(), Quoted(item->GetTemplate()->Name1)) == choices.end())
                choices.push_back(Quoted(item->GetTemplate()->Name1));
        return choices.size() == 1 ? found.front() : nullptr;
    }

    // The core allows the item, and it is of use to the companion's class (no bows for warriors).
    static bool Usable(Player& bot, Item* item)
    {
        ItemTemplate const* proto = item->GetTemplate();
        return bot.CanUseItem(item) == EQUIP_ERR_OK && !Act::UselessWeapon(bot.GetClass(), proto->Class, proto->SubClass);
    }

    static std::string Wearable(Player& bot, std::vector<Item*> const& items)
    {
        std::vector<std::string> names;
        for (Item* item : items)
        {
            ItemTemplate const* proto = item->GetTemplate();
            if (proto->InventoryType != INVTYPE_NON_EQUIP && proto->InventoryType != INVTYPE_BAG && Usable(bot, item) &&
                std::find(names.begin(), names.end(), Quoted(proto->Name1)) == names.end())
                names.push_back(Quoted(proto->Name1));
        }
        return names.empty() ? "nothing in your bags can be worn" : "you could wear " + Lookup::List(names, 5);
    }

    std::string Equip(Player& owner, Player& bot, std::string const& query, uint64 chat, bool confirmed)
    {
        std::vector<Item*> const carried = Carried(bot);
        std::vector<std::string> choices;
        Item* item = Pick(carried, query, choices);
        if (!item && choices.size() > 1)
            return "Which one? In your bags: " + Lookup::List(choices, 4) + ". Ask " + owner.GetName() + " which.";
        if (!item)
        {
            std::vector<Item*> worn;
            for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
                if (Item* on = bot.GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
                    worn.push_back(on);
            std::vector<std::string> wornChoices;
            if (Item* on = Pick(worn, query, wornChoices))
                return "Nothing to do: you already wear " + Quoted(on->GetTemplate()->Name1) + ".";
            std::string const could = Wearable(bot, carried);
            return "There is no " + Quoted(query) + " in your bags; " + could + ". To give you something, " + owner.GetName() +
                " must trade it to you first.";
        }
        ItemTemplate const* proto = item->GetTemplate();
        std::string const name = Quoted(proto->Name1);
        if (proto->InventoryType == INVTYPE_NON_EQUIP)
            return name + ": " + Act::EquipReason(EQUIP_ERR_NOT_EQUIPPABLE);
        if (InventoryResult const use = bot.CanUseItem(item); use != EQUIP_ERR_OK)
            return name + ": " + Act::EquipReason(use, proto->RequiredLevel);
        if (Act::UselessWeapon(bot.GetClass(), proto->Class, proto->SubClass))
            return name + ": bows, guns and crossbows are hunters' weapons; they are no use to a " + ClassName(bot.GetClass()) + ".";
        if (!Runtime::Ready(bot))
            return Busy(bot);
        uint16 dest = 0;
        if (InventoryResult const fit = bot.CanEquipItem(NULL_SLOT, dest, item, !item->IsBag()); fit != EQUIP_ERR_OK)
            return name + ": " + Act::EquipReason(fit, proto->RequiredLevel);
        uint8 const slot = uint8(dest & 0xFF);
        Item* worn = bot.GetItemByPos(dest);
        std::string compare, gain;
        bool worse = false;
        if (!item->IsBag())
        {
            StatsWeightCalculator weights(&bot);
            float const score = weights.CalculateItem(proto->ItemId, item->GetItemRandomPropertyId(), slot);
            float const wornScore = worn ? weights.CalculateItem(worn->GetEntry(), worn->GetItemRandomPropertyId(), slot) : 0.0f;
            worse = worn && score < wornScore * 0.98f;
            gain = Lookup::Gain(score, wornScore);
            compare = worn ? gain + " versus " + Quoted(worn->GetTemplate()->Name1) :
                std::string("the ") + SlotName(slot) + " slot was empty";
        }
        std::string const target = Lookup::Key(proto->Name1);
        if (worse)
        {
            auto const asked = Asks.find(bot.GetGUID().GetCounter());
            if (!confirmed || !Act::Confirms(asked == Asks.end() ? std::nullopt : std::optional<Act::Asked>(asked->second), "equip",
                target, chat, SteadyMs()))
                return AskFirst(owner, bot, "equip", target, chat, name + " is weaker for you than the " + Quoted(worn->GetTemplate()->Name1) +
                    " you wear (" + gain + ").", "equip " + name);
        }
        Asks.erase(bot.GetGUID().GetCounter());
        std::string const wornName = worn ? Quoted(worn->GetTemplate()->Name1) : "";
        WorldPacket packet(CMSG_AUTOEQUIP_ITEM, 2);
        packet << uint8(item->GetSlot()) << uint8(item->GetBagSlot());
        bot.GetSession()->HandleAutoEquipItemOpcode(packet);
        if (bot.GetItemByPos(dest) != item)
            return "Not done: " + name + " would not go on.";
        bot.SaveToDB(false);
        return "Done: you now wear " + name + (compare.empty() ? "" : " (" + compare + ")") + "." +
            (wornName.empty() ? "" : " " + wornName + " went into your bags.");
    }

    std::string Unequip(Player& bot, std::string const& query)
    {
        Item* item = nullptr;
        int const slotWord = Act::SlotWord(query);
        if (slotWord >= 0)
        {
            uint8 const slot = uint8(slotWord);
            Item* first = bot.GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
            Item* second = slot == EQUIPMENT_SLOT_FINGER1 || slot == EQUIPMENT_SLOT_TRINKET1 ?
                bot.GetItemByPos(INVENTORY_SLOT_BAG_0, slot + 1) : nullptr;
            if (first && second)
                return std::string("Which one? You wear ") + Quoted(first->GetTemplate()->Name1) + " and " +
                    Quoted(second->GetTemplate()->Name1) + ".";
            item = first ? first : second;
            if (!item)
                return std::string("Nothing to do: you wear nothing in your ") + SlotName(slot) + " slot.";
        }
        else
        {
            std::vector<Item*> worn;
            for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
                if (Item* on = bot.GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
                    worn.push_back(on);
            std::vector<std::string> choices;
            item = Pick(worn, query, choices);
            if (!item && choices.size() > 1)
                return "Which one? You wear " + Lookup::List(choices, 4) + ".";
            if (!item)
                return "You are not wearing anything called " + Quoted(query) + ".";
        }
        if (!Runtime::Ready(bot))
            return Busy(bot);
        std::string const name = Quoted(item->GetTemplate()->Name1);
        char const* slotName = SlotName(item->GetSlot());
        if (InventoryResult const off = bot.CanUnequipItem(item->GetPos(), true); off != EQUIP_ERR_OK)
            return name + ": " + Act::EquipReason(off);
        ItemPosCountVec dest;
        if (bot.CanStoreItem(NULL_BAG, NULL_SLOT, dest, item, false) != EQUIP_ERR_OK)
            return "Not done: your bags are full, so " + name + " has nowhere to go.";
        bot.RemoveItem(item->GetBagSlot(), item->GetSlot(), true);
        bot.StoreItem(dest, item, true);
        bot.SaveToDB(false);
        return "Done: " + name + " is off and in your bags. Your " + slotName + " slot is empty now.";
    }

    std::string Bags(Player& bot)
    {
        std::vector<Item*> const carried = Carried(bot);
        uint32 free = 0, size = 0;
        for (uint8 i = INVENTORY_SLOT_ITEM_START; i < INVENTORY_SLOT_ITEM_END; ++i, ++size)
            free += bot.GetItemByPos(INVENTORY_SLOT_BAG_0, i) ? 0 : 1;
        for (uint8 i = INVENTORY_SLOT_BAG_START; i < INVENTORY_SLOT_BAG_END; ++i)
            if (Bag* bag = bot.GetBagByPos(i))
            {
                size += bag->GetBagSize();
                free += bag->GetFreeSlots();
            }
        std::vector<std::string> wear, other;
        std::map<std::string, uint32> counts;
        std::vector<std::string> order;
        for (Item* item : carried)
        {
            ItemTemplate const* proto = item->GetTemplate();
            if (proto->InventoryType != INVTYPE_NON_EQUIP && proto->InventoryType != INVTYPE_BAG)
            {
                std::string line = Quoted(proto->Name1);
                if (!Usable(bot, item))
                    line += " (cannot use)";
                else if (std::string const upgrade = Upgrade(bot, *proto); !upgrade.empty())
                    line += " (" + upgrade + ")";
                wear.push_back(line);
                continue;
            }
            if (!counts.count(proto->Name1))
                order.push_back(proto->Name1);
            counts[proto->Name1] += item->GetCount();
        }
        for (auto const& name : order)
            other.push_back(Quoted(name) + (counts[name] > 1 ? " x" + std::to_string(counts[name]) : ""));
        uint32 const money = bot.GetMoney();
        std::string text = "Your bags: " + std::to_string(size - free) + " of " + std::to_string(size) + " slots used.";
        text += wear.empty() ? " Nothing to wear in them." : " Gear: " + Lookup::List(wear, 8) + ".";
        if (!other.empty())
            text += " Other things: " + Lookup::List(other, 12) + ".";
        text += " Money: " + std::to_string(money / 10000) + " gold, " + std::to_string(money / 100 % 100) + " silver, " +
            std::to_string(money % 100) + " copper.";
        return text;
    }

    // ---- Vendors (sell, repair) -------------------------------------------------------------------

    static std::string Money(uint64 copper)
    {
        std::vector<std::string> parts;
        if (copper >= 10000)
            parts.push_back(std::to_string(copper / 10000) + " gold");
        if (copper / 100 % 100)
            parts.push_back(std::to_string(copper / 100 % 100) + " silver");
        if (copper % 100 || parts.empty())
            parts.push_back(std::to_string(copper % 100) + " copper");
        return Lookup::List(parts, 3);
    }

    struct VendorCheck
    {
        Player const* bot;
        uint32 flag;
        bool operator()(Creature* npc) const
        {
            return npc->IsAlive() && npc->HasFlag(UNIT_FIELD_NPC_FLAGS, flag) && !npc->IsHostileTo(bot) && npc->IsVisible() &&
                bot->IsWithinDistInMap(npc, Act::VendorReach) && npc->GetEntry() != 27914; // not the Ethereal Soul-Trader
        }
    };

    static Creature* NearVendor(Player& bot, uint32 flag)
    {
        std::list<Creature*> found;
        VendorCheck check{&bot, flag};
        Trinity::CreatureListSearcher<VendorCheck> searcher(&bot, found, check);
        bot.VisitNearbyGridObject(Act::VendorReach, searcher);
        Creature* best = nullptr;
        for (Creature* npc : found)
            if (!best || bot.GetDistance(npc) < bot.GetDistance(best))
                best = npc;
        return best;
    }

    // No vendor within reach: the nearest friendly one on this map from the spawn data, as a hint.
    static std::string FarVendor(Player& bot, uint32 flag, char const* kind)
    {
        FactionTemplateEntry const* mine = bot.GetFactionTemplateEntry();
        CreatureData const* best = nullptr;
        CreatureTemplate const* bestNpc = nullptr;
        float bestDistance = 0.0f;
        for (auto const& [spawn, data] : sObjectMgr->GetAllCreatureData())
        {
            if (data.mapId != bot.GetMapId() || !(data.phaseMask & bot.GetPhaseMask()))
                continue;
            CreatureTemplate const* npc = sObjectMgr->GetCreatureTemplate(data.id);
            if (!npc || !(npc->npcflag & flag) || npc->Entry == 27914)
                continue;
            FactionTemplateEntry const* theirs = sFactionTemplateStore.LookupEntry(npc->faction);
            if (!mine || !theirs || theirs->IsHostileTo(*mine))
                continue;
            float const distance = std::hypot(data.posX - bot.GetPositionX(), data.posY - bot.GetPositionY());
            if (!best || distance < bestDistance)
            {
                best = &data;
                bestNpc = npc;
                bestDistance = distance;
            }
        }
        std::string text = std::string("Not done: no ") + kind + " within " + std::to_string(int(Act::VendorReach)) +
            " yards, and you do not wander off alone.";
        if (!best)
            return text + " You know of none nearby; ask to be led to one.";
        std::string where = Lookup::Away(bot.GetPositionX(), bot.GetPositionY(), best->posX, best->posY);
        float x = best->posX, y = best->posY;
        uint32 const zone = bot.GetZoneId();
        sDBCManager.Map2ZoneCoordinates(x, y, zone);
        if (bestDistance < 1500.0f && x > 0.0f && x < 100.0f && y > 0.0f && y < 100.0f)
            where += " (" + Lookup::MapPoint(x, y) + ")";
        return text + " The nearest is " + bestNpc->Name + (bestNpc->SubName.empty() ? "" : " <" + bestNpc->SubName + ">") + ", " +
            where + ". If they lead you there, you will do it.";
    }

    static bool QuestItem(ItemTemplate const& proto)
    {
        return proto.Class == ITEM_CLASS_QUEST || proto.Bonding == BIND_QUEST || proto.StartQuest;
    }

    static bool Sellable(Item* item)
    {
        ItemTemplate const* proto = item->GetTemplate();
        return proto->SellPrice > 0 && !QuestItem(*proto) && proto->Quality != ITEM_QUALITY_HEIRLOOM && !item->IsNotEmptyBag() &&
            !item->HasFlag(ITEM_FIELD_DYNAMIC_FLAGS, ITEM_FLAG_REFUNDABLE) && !item->IsBroken();
    }

    // Gear no specialization of the companion would wear from what it has, or that it cannot use (not just
    // not yet: higher-level gear it could use later stays), and grey items.
    static std::vector<Item*> Spare(Player& bot)
    {
        std::vector<Item*> const carried = Carried(bot);
        std::vector<Item*> items;
        for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
            if (Item* item = bot.GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
                items.push_back(item);
        for (Item* item : carried)
            if (item->GetTemplate()->InventoryType != INVTYPE_NON_EQUIP && !item->IsBag() && Usable(bot, item))
                items.push_back(item);
        std::set<Item*> kept;
        for (ClassSpec const& spec : SpecsOf(bot.GetClass()))
            for (Item* item : BestSet(bot, spec, items).chosen)
                kept.insert(item);
        std::vector<Item*> spare;
        for (Item* item : carried)
        {
            ItemTemplate const* proto = item->GetTemplate();
            if (!Sellable(item))
                continue;
            bool const gear = (proto->Class == ITEM_CLASS_WEAPON || proto->Class == ITEM_CLASS_ARMOR) &&
                proto->InventoryType != INVTYPE_NON_EQUIP && !item->IsBag();
            bool const later = gear && bot.CanUseItem(item) == EQUIP_ERR_CANT_EQUIP_LEVEL_I &&
                !Act::UselessWeapon(bot.GetClass(), proto->Class, proto->SubClass);
            if (proto->Quality == ITEM_QUALITY_POOR || (gear && !later && !kept.count(item)))
                spare.push_back(item);
        }
        return spare;
    }

    static uint64 Worth(std::vector<Item*> const& items)
    {
        uint64 total = 0;
        for (Item* item : items)
            total += uint64(item->GetTemplate()->SellPrice) * item->GetCount();
        return total;
    }

    static std::vector<std::string> Names(std::vector<Item*> const& items)
    {
        std::vector<std::string> names;
        for (Item* item : items)
            names.push_back(Quoted(item->GetTemplate()->Name1) + (item->GetCount() > 1 ? " x" + std::to_string(item->GetCount()) : ""));
        return names;
    }

    static uint32 FreeSlots(Player& bot)
    {
        uint32 free = 0;
        for (uint8 i = INVENTORY_SLOT_ITEM_START; i < INVENTORY_SLOT_ITEM_END; ++i)
            free += bot.GetItemByPos(INVENTORY_SLOT_BAG_0, i) ? 0 : 1;
        for (uint8 i = INVENTORY_SLOT_BAG_START; i < INVENTORY_SLOT_BAG_END; ++i)
            if (Bag* bag = bot.GetBagByPos(i))
                free += bag->GetFreeSlots();
        return free;
    }

    std::string SellAt(Player& owner, Player& bot, std::string const& query, uint64 chat, bool confirmed)
    {
        Act::Sell const what = Act::SellWhat(query);
        std::vector<Item*> items;
        std::string target;
        if (what == Act::Sell::Named)
        {
            std::vector<std::string> choices;
            Item* item = Pick(Carried(bot), query, choices);
            if (!item && choices.size() > 1)
                return "Which one? In your bags: " + Lookup::List(choices, 4) + ". Ask " + owner.GetName() + " which.";
            if (!item)
            {
                std::vector<Item*> worn;
                for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
                    if (Item* on = bot.GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
                        worn.push_back(on);
                std::vector<std::string> wornChoices;
                if (Item* on = Pick(worn, query, wornChoices))
                    return "Not done: you wear " + Quoted(on->GetTemplate()->Name1) + "; you sell only what is in your bags.";
                return "There is no " + Quoted(query) + " in your bags.";
            }
            ItemTemplate const* proto = item->GetTemplate();
            if (QuestItem(*proto))
                return "Not done: " + Quoted(proto->Name1) + " is for a quest; it stays.";
            if (!Sellable(item))
                return "Not done: no merchant buys " + Quoted(proto->Name1) + ".";
            items.push_back(item);
            target = Lookup::Key(proto->Name1);
        }
        else
        {
            items = what == Act::Sell::Junk ? std::vector<Item*>{} : Spare(bot);
            if (what == Act::Sell::Junk)
                for (Item* item : Carried(bot))
                    if (item->GetTemplate()->Quality == ITEM_QUALITY_POOR && Sellable(item))
                        items.push_back(item);
            target = what == Act::Sell::Junk ? "junk" : "spare";
            if (items.empty())
                return what == Act::Sell::Junk ? "Nothing to do: you carry no junk. To sell other things, say which, or sell your "
                    "spare gear." : "Nothing to do: everything you carry is gear you would wear, gear for later, or not sellable.";
        }
        (void)chat;
        (void)confirmed; // selling needs no yes (user, Dec 17): nothing of worth goes, and the merchant buys back
        if (!Runtime::Ready(bot) || !owner.IsAlive())
            return Busy(bot);
        Creature* vendor = NearVendor(bot, UNIT_NPC_FLAG_VENDOR);
        if (!vendor)
            return FarVendor(bot, UNIT_NPC_FLAG_VENDOR, "merchant");
        Asks.erase(bot.GetGUID().GetCounter());
        Errand errand;
        errand.owner = owner.GetGUID();
        errand.vendor = vendor->GetGUID();
        errand.vendorName = vendor->GetName();
        for (Item* item : items)
            errand.items.push_back(item->GetGUID());
        return Begin(owner, bot, *vendor, std::move(errand), "sell " + Lookup::List(Names(items), 8) + " (worth " + Money(Worth(items)) + ")");
    }

    std::string RepairAt(Player& owner, Player& bot)
    {
        bool worn = false;
        for (uint8 i = EQUIPMENT_SLOT_START; i < INVENTORY_SLOT_ITEM_END && !worn; ++i)
            if (Item* item = bot.GetItemByPos(INVENTORY_SLOT_BAG_0, i))
                worn = item->GetUInt32Value(ITEM_FIELD_MAX_DURABILITY) &&
                    item->GetUInt32Value(ITEM_FIELD_DURABILITY) < item->GetUInt32Value(ITEM_FIELD_MAX_DURABILITY);
        if (!worn)
            return "Nothing to do: none of your gear is damaged.";
        if (!Runtime::Ready(bot) || !owner.IsAlive())
            return Busy(bot);
        Creature* vendor = NearVendor(bot, UNIT_NPC_FLAG_REPAIR);
        if (!vendor)
            return FarVendor(bot, UNIT_NPC_FLAG_REPAIR, "smith who repairs");
        Errand errand;
        errand.owner = owner.GetGUID();
        errand.vendor = vendor->GetGUID();
        errand.vendorName = vendor->GetName();
        errand.repair = true;
        return Begin(owner, bot, *vendor, std::move(errand), "repair your gear with your own money (you have " + Money(bot.GetMoney()) + ")");
    }

    struct Errand
    {
        ObjectGuid owner;
        ObjectGuid vendor;
        std::string vendorName;
        bool repair = false;
        std::vector<ObjectGuid> items;
        bool restoreFollow = false;
        int64 started = 0;
        int64 moved = 0;
        bool finished = false;
        bool own = false;   // its own idea, not asked in chat: told at once
        std::string report; // told once the chat answer about the errand is out
    };

    // Walk to the vendor (or act at once when already there); the companion tells its owner how it went.
    std::string Begin(Player& owner, Player& bot, Creature& vendor, Errand errand, std::string const& what)
    {
        uint32 const id = bot.GetGUID().GetCounter();
        if (bot.GetNPCIfCanInteractWith(vendor.GetGUID(), errand.repair ? UNIT_NPC_FLAG_REPAIR : UNIT_NPC_FLAG_VENDOR))
        {
            std::string const done = Finish(bot, errand);
            return done;
        }
        auto* ai = GET_PLAYERBOT_AI(&bot);
        if (!ai || ai->GetMaster() != &owner)
            return "Not done: you are not following " + owner.GetName() + " right now.";
        errand.restoreFollow = ai->HasStrategy("follow", BOT_STATE_NON_COMBAT);
        if (errand.restoreFollow)
            ai->ChangeStrategy("-follow", BOT_STATE_NON_COMBAT);
        errand.started = errand.moved = SteadyMs();
        int const yards = int(bot.GetDistance(&vendor) + 0.5f);
        std::string const name = errand.vendorName;
        Errands[id] = std::move(errand);
        Walk(bot, vendor);
        return "Under way: you are walking to " + name + " (" + std::to_string(yards) + " yards) to " + what +
            ". It is not done yet; you will tell " + owner.GetName() + " when it is. Do not say it is done.";
    }

    static void Walk(Player& bot, Creature& vendor)
    {
        float x, y, z;
        vendor.GetContactPoint(&bot, x, y, z, 1.5f);
        bot.GetMotionMaster()->MovePoint(0, x, y, z);
    }

    // At the vendor: sell or repair. Returns what happened.
    // `told`: the companion says it to its owner itself (first person), not the model.
    std::string Finish(Player& bot, Errand const& errand, bool told = false)
    {
        std::string const you = told ? "me" : "you", your = told ? "my" : "your", have = told ? "I have" : "you have";
        Creature* vendor = bot.GetNPCIfCanInteractWith(errand.vendor, errand.repair ? UNIT_NPC_FLAG_REPAIR : UNIT_NPC_FLAG_VENDOR);
        if (!vendor)
            return "Not done: " + errand.vendorName + " would not deal with " + you + ".";
        bot.SetFacingToObject(vendor);
        if (errand.repair)
        {
            uint64 const before = bot.GetMoney();
            bot.DurabilityRepairAll(true, bot.GetReputationPriceDiscount(vendor), false);
            uint64 const paid = before - bot.GetMoney();
            bool left = false;
            for (uint8 i = EQUIPMENT_SLOT_START; i < INVENTORY_SLOT_ITEM_END && !left; ++i)
                if (Item* item = bot.GetItemByPos(INVENTORY_SLOT_BAG_0, i))
                    left = item->GetUInt32Value(ITEM_FIELD_DURABILITY) < item->GetUInt32Value(ITEM_FIELD_MAX_DURABILITY);
            bot.SaveToDB(false);
            if (!paid)
                return "Not done: " + std::string(told ? "I" : "you") + " could not pay " + errand.vendorName + " for any repairs (" + have +
                    " " + Money(before) + ").";
            return "Done: " + errand.vendorName + " repaired " + your + " gear for " + Money(paid) +
                (left ? std::string(", but ") + (told ? "I" : "you") + " could not pay for all of it" : "") + ". " +
                (told ? "I have " : "You have ") + Money(bot.GetMoney()) + " left.";
        }
        std::vector<std::string> sold;
        uint64 earned = 0;
        for (ObjectGuid const guid : errand.items)
        {
            Item* item = bot.GetItemByGuid(guid);
            if (!item || !Sellable(item) || (item->GetBagSlot() == INVENTORY_SLOT_BAG_0 && item->GetSlot() < EQUIPMENT_SLOT_END))
                continue;
            ItemTemplate const* proto = item->GetTemplate();
            uint32 const count = item->GetCount();
            uint64 const money = uint64(proto->SellPrice) * count;
            sold.push_back(Quoted(proto->Name1) + (count > 1 ? " x" + std::to_string(count) : ""));
            bot.ItemRemovedQuestCheck(item->GetEntry(), count);
            bot.RemoveItem(item->GetBagSlot(), item->GetSlot(), true);
            item->RemoveFromUpdateQueueOf(&bot);
            bot.AddItemToBuyBackSlot(item);
            bot.ModifyMoney(int64(money));
            earned += money;
        }
        bot.SaveToDB(false);
        if (sold.empty())
            return "Not done: those things were no longer in " + your + " bags.";
        return "Done: sold " + Lookup::List(sold, 8) + " to " + errand.vendorName + " for " + Money(earned) + ". " +
            std::to_string(FreeSlots(bot)) + " bag slots free now.";
    }

    // World thread, every update: errands walk on, finish at the vendor, or give up.
    void RunErrands()
    {
        if (Errands.empty())
            return;
        int64 const now = SteadyMs();
        for (auto it = Errands.begin(); it != Errands.end(); )
        {
            Errand& errand = it->second;
            Player* owner = ObjectAccessor::FindConnectedPlayer(errand.owner);
            if (errand.finished)
            {
                // A short walk ends before the companion has said it is going; tell after that.
                if (!errand.own && now - errand.started < Act::ReportMs)
                {
                    ++it;
                    continue;
                }
                Player* bot = owner ? ObjectAccessor::FindConnectedPlayer(ObjectGuid(HighGuid::Player, it->first)) : nullptr;
                if (bot && bot->IsInWorld() && owner->IsInWorld())
                    bot->Whisper(errand.report, LANG_UNIVERSAL, owner);
                it = Errands.erase(it);
                continue;
            }
            Player* bot = owner ? ObjectAccessor::FindConnectedPlayer(ObjectGuid(HighGuid::Player, it->first)) : nullptr;
            auto* ai = bot ? GET_PLAYERBOT_AI(bot) : nullptr;
            bool const ours = ai && ai->GetMaster() == owner;
            std::string result;
            Creature* vendor = ours && bot->IsInWorld() ? ObjectAccessor::GetCreature(*bot, errand.vendor) : nullptr;
            if (!ours || !bot->IsInWorld())
                result = "";
            else if (!bot->IsAlive() || bot->IsInCombat())
                result = "I had to stop on the way to " + errand.vendorName + "; nothing was " + (errand.repair ? "repaired." : "sold.");
            else if (!vendor || !vendor->IsAlive() || !bot->IsWithinDistInMap(vendor, Act::VendorReach + 20.0f))
                result = "I lost sight of " + errand.vendorName + "; nothing was " + (errand.repair ? "repaired." : "sold.");
            else if (bot->GetNPCIfCanInteractWith(errand.vendor, errand.repair ? UNIT_NPC_FLAG_REPAIR : UNIT_NPC_FLAG_VENDOR))
                result = Finish(*bot, errand, true);
            else if (now - errand.started > Act::ErrandMs)
                result = "I could not reach " + errand.vendorName + "; nothing was " + (errand.repair ? "repaired." : "sold.");
            else
            {
                if (!bot->isMoving() && now - errand.moved > 1000)
                {
                    errand.moved = now;
                    Walk(*bot, *vendor);
                }
                ++it;
                continue;
            }
            if (ours && errand.restoreFollow && !ai->HasStrategy("follow", BOT_STATE_NON_COMBAT))
                ai->ChangeStrategy("+follow", BOT_STATE_NON_COMBAT);
            if (ours && errand.own && result.compare(0, 6, "Done: ") != 0)
                Watches[owner->GetGUID().GetCounter()].nextErrand = now + Act::Tend::FailedMs;
            if (ours && !result.empty())
            {
                TC_LOG_INFO("server.legends", "Companion errand for owner %u%s: %s", owner->GetGUID().GetCounter(),
                    errand.own ? " (its own)" : "", result.c_str());
                // The world's own words, plain: "Done: sold ..." becomes "Sold ...".
                std::string said = result.compare(0, 6, "Done: ") == 0 ? result.substr(6) : result.compare(0, 10, "Not done: ") == 0 ?
                    result.substr(10) : result;
                if (!said.empty())
                    said[0] = char(std::toupper(static_cast<unsigned char>(said[0])));
                errand.report = said.size() > 250 ? said.substr(0, 247) + "..." : said;
                errand.finished = true;
                ++it;
                continue;
            }
            it = Errands.erase(it);
        }
    }

    static unsigned WorstPercent(Player& bot)
    {
        unsigned worst = 100;
        // What it wears and what it keeps in its backpack (as RepairAt counts).
        for (uint8 slot = EQUIPMENT_SLOT_START; slot < INVENTORY_SLOT_ITEM_END; ++slot)
            if (Item* item = bot.GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
                if (uint32 const max = item->GetUInt32Value(ITEM_FIELD_MAX_DURABILITY))
                    worst = std::min<unsigned>(worst, item->GetUInt32Value(ITEM_FIELD_DURABILITY) * 100 / max);
        return worst;
    }

    // Junk and spare gear it would sell on its own (Spare() includes the junk).
    static std::vector<Item*> ToSell(Player& bot)
    {
        std::vector<Item*> items = Spare(bot);
        items.erase(std::remove_if(items.begin(), items.end(), [](Item* item) { return !Sellable(item); }), items.end());
        return items;
    }

    // World thread, every CheckMs: summoned companions sell and repair on their own when passing a vendor
    // (Act::Tend), and mention full bags or badly worn gear when none is at hand.
    void Tend()
    {
        if (!Tending)
        {
            Watches.clear();
            return;
        }
        int64 const now = SteadyMs();
        if (now < NextTend)
            return;
        NextTend = now + Act::Tend::CheckMs;
        std::set<uint32> seen;
        for (Pair const& pair : Companions.Pairs())
        {
            Player* owner = ObjectAccessor::FindConnectedPlayer(pair.owner);
            Player* bot = owner ? ObjectAccessor::FindConnectedPlayer(pair.binding.bot) : nullptr;
            auto* ai = bot ? GET_PLAYERBOT_AI(bot) : nullptr;
            if (!ai || ai->GetMaster() != owner || !owner->IsInWorld() || !bot->IsInWorld() || bot->GetMap() != owner->GetMap())
                continue;
            uint32 const id = owner->GetGUID().GetCounter();
            seen.insert(id);
            Watch& watch = Watches[id];
            if (watch.still == 0 || std::hypot(owner->GetPositionX() - watch.x, owner->GetPositionY() - watch.y) > 1.0f || owner->isMoving())
            {
                watch.x = owner->GetPositionX();
                watch.y = owner->GetPositionY();
                watch.still = now;
            }
            Act::Tend::State state;
            state.settled = Runtime::Ready(*owner) && Runtime::Ready(*bot) && !owner->HasUnitState(UNIT_STATE_IN_FLIGHT);
            state.instance = bot->GetMap()->Instanceable();
            state.guiding = Companions.Guiding(owner->GetGUID());
            state.busy = Errands.count(bot->GetGUID().GetCounter()) != 0 || now < watch.nextErrand;
            state.ownerStillMs = now - watch.still;
            state.ownerYards = bot->GetDistance(owner);
            state.worstPercent = WorstPercent(*bot);
            if (!state.settled || state.instance || state.guiding)
                continue;
            Creature* vendor = NearVendor(*bot, UNIT_NPC_FLAG_VENDOR);
            Creature* smith = NearVendor(*bot, UNIT_NPC_FLAG_REPAIR);
            state.vendor = vendor != nullptr;
            state.smith = smith != nullptr;
            std::vector<Item*> const items = vendor ? ToSell(*bot) : std::vector<Item*>{};
            state.toSell = unsigned(items.size());
            if (!vendor)
                for (Item* item : Carried(*bot))
                    state.toSell += item->GetTemplate()->Quality == ITEM_QUALITY_POOR && Sellable(item) ? 1 : 0;
            Act::Tend::Go const go = Act::Tend::Next(state);
            if (go == Act::Tend::Go::None)
            {
                Act::Tend::Say const say = Act::Tend::Mention(state, FreeSlots(*bot), now - watch.saidBags, now - watch.saidWorn);
                if (say == Act::Tend::Say::Bags)
                {
                    watch.saidBags = now;
                    bot->Whisper(state.toSell ? "My pack is nearly full. When we pass a merchant, I will sell what I do not need." :
                        "My pack is nearly full, and all of it is worth keeping. Tell me what to part with.", LANG_UNIVERSAL, owner);
                }
                else if (say == Act::Tend::Say::Worn)
                {
                    watch.saidWorn = now;
                    bot->Whisper("My gear is badly worn. When we pass a smith, I will have it mended.", LANG_UNIVERSAL, owner);
                }
                continue;
            }
            Creature& at = go == Act::Tend::Go::Sell ? *vendor : *smith;
            Errand errand;
            errand.owner = owner->GetGUID();
            errand.vendor = at.GetGUID();
            errand.vendorName = at.GetName();
            errand.repair = go == Act::Tend::Go::Repair;
            errand.own = true;
            for (Item* item : items)
                if (!errand.repair)
                    errand.items.push_back(item->GetGUID());
            watch.nextErrand = now + Act::Tend::AfterMs;
            TC_LOG_INFO("server.legends", "Companion %u for owner %u goes to %s on its own to %s", bot->GetGUID().GetCounter(), id,
                errand.vendorName.c_str(), errand.repair ? "repair" : ("sell " + std::to_string(items.size()) + " things").c_str());
            if (bot->GetNPCIfCanInteractWith(at.GetGUID(), errand.repair ? UNIT_NPC_FLAG_REPAIR : UNIT_NPC_FLAG_VENDOR))
            {
                std::string result = Finish(*bot, errand, true);
                TC_LOG_INFO("server.legends", "Companion errand for owner %u (its own): %s", id, result.c_str());
                if (result.compare(0, 6, "Done: ") != 0)
                {
                    watch.nextErrand = now + Act::Tend::FailedMs;
                    continue;
                }
                result = result.substr(6);
                result[0] = char(std::toupper(static_cast<unsigned char>(result[0])));
                bot->Whisper(result.size() > 250 ? result.substr(0, 247) + "..." : result, LANG_UNIVERSAL, owner);
                continue;
            }
            errand.restoreFollow = ai->HasStrategy("follow", BOT_STATE_NON_COMBAT);
            if (errand.restoreFollow)
                ai->ChangeStrategy("-follow", BOT_STATE_NON_COMBAT);
            errand.started = errand.moved = now;
            Errands[bot->GetGUID().GetCounter()] = std::move(errand);
            Walk(*bot, at);
        }
        for (auto it = Watches.begin(); it != Watches.end(); )
            it = seen.count(it->first) ? std::next(it) : Watches.erase(it);
    }

    void Gear(Job& job, Player& owner)
    {
        StatsWeightCalculator weights(&owner);
        std::string spec;
        if (owner.GetSpecialization() != SPEC_NONE)
            if (ChrSpecializationEntry const* entry = sChrSpecializationStore.LookupEntry(uint32(owner.GetSpecialization())); entry && entry->Name)
                spec = std::string(entry->Name) + " ";
        uint32 total = 0, filled = 0;
        std::vector<std::pair<uint32, std::string>> worn;
        std::vector<std::string> empty;
        for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
        {
            if (slot == EQUIPMENT_SLOT_BODY || slot == EQUIPMENT_SLOT_TABARD || slot == EQUIPMENT_SLOT_RANGED)
                continue;
            Item* item = owner.GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
            if (!item)
            {
                if (slot != EQUIPMENT_SLOT_OFFHAND)
                    empty.push_back(SlotName(slot));
                continue;
            }
            ItemTemplate const* proto = item->GetTemplate();
            total += proto->ItemLevel;
            ++filled;
            worn.push_back({proto->ItemLevel, std::string(SlotName(slot)) + " " + Quoted(proto->Name1) + " (item level " +
                std::to_string(proto->ItemLevel) + ")"});
        }
        job.text = owner.GetName() + " (" + spec + ClassName(owner.GetClass()) + ", level " + std::to_string(owner.GetLevel()) + ")";
        if (filled)
            job.text += " wears gear of average item level " + std::to_string(total / filled) + " over " + std::to_string(filled) + " slots.";
        if (!empty.empty())
            job.text += " Empty: " + Lookup::List(empty, 4) + ".";
        std::sort(worn.begin(), worn.end());
        std::vector<std::string> weakest;
        for (auto const& [level, line] : worn)
            if (weakest.size() < 3)
                weakest.push_back(line);
        if (!weakest.empty())
            job.text += " Weakest: " + Lookup::List(weakest, 3) + ".";
        // Upgrades already in the bags, and from quests in the log.
        std::vector<std::pair<float, std::string>> upgrades;
        auto const consider = [&](ItemTemplate const* proto, std::string const& from)
        {
            if (!proto || proto->InventoryType == INVTYPE_NON_EQUIP || proto->InventoryType == INVTYPE_BAG ||
                owner.CanUseItem(proto) != EQUIP_ERR_OK)
                return;
            std::vector<uint8> const slots = SlotsFor(owner, *proto);
            if (slots.empty())
                return;
            float wornScore = 1e9f;
            Item* wornItem = nullptr;
            for (uint8 slot : slots)
            {
                Item* other = nullptr;
                float const score = Worn(weights, owner, slot, &other);
                if (score < wornScore)
                {
                    wornScore = score;
                    wornItem = other;
                }
            }
            float const score = weights.CalculateItem(proto->ItemId, 0, slots.front());
            if (wornItem && wornItem->GetEntry() == proto->ItemId)
                return;
            if (score > wornScore * 1.02f || (!wornItem && score > 0.0f))
                upgrades.push_back({wornScore > 0.0f ? (score - wornScore) / wornScore : 10.0f, Quoted(proto->Name1) + " " + from +
                    " for " + SlotName(slots.front()) + " (" + Lookup::Gain(score, wornItem ? wornScore : 0.0f) + ")"});
        };
        for (uint8 i = INVENTORY_SLOT_ITEM_START; i < INVENTORY_SLOT_ITEM_END; ++i)
            if (Item* item = owner.GetItemByPos(INVENTORY_SLOT_BAG_0, i))
                consider(item->GetTemplate(), "in the bags");
        for (uint8 i = INVENTORY_SLOT_BAG_START; i < INVENTORY_SLOT_BAG_END; ++i)
            if (Bag* bag = owner.GetBagByPos(i))
                for (uint32 j = 0; j < bag->GetBagSize(); ++j)
                    if (Item* item = bag->GetItemByPos(uint8(j)))
                        consider(item->GetTemplate(), "in the bags");
        for (Logged const& entry : Log(owner))
        {
            for (uint32 item : entry.quest->RewardChoiceItemId)
                if (item)
                    consider(sObjectMgr->GetItemTemplate(item), "from " + Quoted(entry.quest->GetLogTitle()));
            for (uint32 item : entry.quest->RewardItemId)
                if (item)
                    consider(sObjectMgr->GetItemTemplate(item), "from " + Quoted(entry.quest->GetLogTitle()));
        }
        std::sort(upgrades.rbegin(), upgrades.rend());
        std::vector<std::string> lines;
        for (auto const& [gain, line] : upgrades)
            lines.push_back(line);
        job.text += lines.empty() ? " No upgrades in the bags or from quests in the log." : " Upgrades: " + Lookup::List(lines, 3) + ".";
    }

    Runtime& Companions;
    bool Enabled = false;
    bool Acting = false;
    bool Tending = false;
    int64 NextTend = 0;
    struct Watch
    {
        float x = 0.0f, y = 0.0f;
        int64 still = 0;       // since when the owner stands still
        int64 nextErrand = 0;  // its own errands wait until then
        int64 saidBags = -Act::Tend::MentionMs;
        int64 saidWorn = -Act::Tend::MentionMs;
    };
    std::map<uint32, Watch> Watches;  // per owner
    std::map<uint32, Act::Asked> Asks; // per companion: what it asked its owner to confirm
    std::map<uint32, Errand> Errands;  // per companion: a walk to a vendor in progress
    bool Polling = false;
    Clock::time_point NextPoll{};
    QueryCallbackProcessor Queries;
    std::map<uint64, Job> Jobs;
    std::map<uint64, Clock::time_point> Recent; // answered ids, ignored by polls that raced the update
    std::unique_ptr<Index> Data;
    std::vector<Named> Spells;  // built once: spells and areas do not reload
    std::vector<Named> Areas;
};
}

#endif
