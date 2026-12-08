#ifndef LOA_LEGENDS_SAGE_REALM_FACTS_H
#define LOA_LEGENDS_SAGE_REALM_FACTS_H

#include "Lookup.h"

#include "CellImpl.h"
#include "Chat.h"
#include "ConditionMgr.h"
#include "Creature.h"
#include "GridNotifiersImpl.h"
#include "Log.h"
#include "Map.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "WorldDataRevision.h"
#include "WorldSession.h"

#include <array>
#include <chrono>
#include <list>
#include <memory>

namespace LegendsBots::Sage
{
// Used only by the world thread: ordinary chat commands are PROCESS_THREADUNSAFE.
class RealmFacts
{
public:
    void Configure(bool enabled)
    {
        _enabled = enabled;
        if (!_enabled)
            _index.reset();
    }

    void Refresh()
    {
        if (!_enabled || (_index && _index->revision == WorldDataRevision::Templates()))
            return;

        auto index = std::make_unique<Index>();
        index->revision = WorldDataRevision::Templates();
        for (auto const& [id, item] : *sObjectMgr->GetItemTemplateStore())
            index->names[Slot(Kind::Item)].Add(item.Name1, id);
        for (auto const& [id, quest] : sObjectMgr->GetQuestTemplates())
            index->names[Slot(Kind::Quest)].Add(quest->GetLogTitle(), id);
        for (auto const& [id, npc] : *sObjectMgr->GetCreatureTemplates())
        {
            index->names[Slot(Kind::Npc)].Add(npc.Name, id);
            index->names[Slot(Kind::Npc)].Add(npc.FemaleName, id);
        }
        _index = std::move(index);
    }

    bool Reply(ChatHandler& chat, Kind kind, char const* args)
    {
        if (!_enabled)
        {
            chat.SendSysMessage("Sage is disabled.");
            return true;
        }
        if (!_index || _index->revision != WorldDataRevision::Templates())
        {
            chat.SendSysMessage("Sage is refreshing realm data. Try again shortly.");
            return true;
        }
        Player* player = chat.GetSession()->GetPlayer();
        if (!player || !player->IsInWorld() || chat.GetSession()->IsBot())
            return true;
        Query const query = Parse(kind, args ? args : "");
        if (!query)
        {
            chat.SendSysMessage("Usage: .legends sage item|quest|npc <ID or exact base name>. Item and quest links also work.");
            return true;
        }
        uint32 id = query.id;
        if (!id)
        {
            auto const* ids = _index->names[Slot(kind)].Find(query.name);
            if (ids && ids->size() > 1)
            {
                std::string options;
                for (size_t i = 0; i < ids->size() && i < 5; ++i)
                    options += (i ? ", " : "") + std::to_string((*ids)[i]);
                chat.PSendSysMessage("Sage: ambiguous name. Retry with an ID: %s%s.", options.c_str(), ids->size() > 5 ? ", ..." : "");
                return true;
            }
            if (ids)
                id = ids->front();
        }

        ItemTemplate const* item = kind == Kind::Item && id ? sObjectMgr->GetItemTemplate(id) : nullptr;
        Quest const* quest = kind == Kind::Quest && id ? sObjectMgr->GetQuestTemplate(id) : nullptr;
        CreatureTemplate const* npc = kind == Kind::Npc && id ? sObjectMgr->GetCreatureTemplate(id) : nullptr;
        if (!item && !quest && !npc)
        {
            chat.SendSysMessage("Sage: no matching realm template. Use an ID, a matching link, or the exact base name.");
            return true;
        }
        char const* label = item ? "Item" : quest ? "Quest" : "NPC";
        std::string const& name = item ? item->Name1 : quest ? quest->GetLogTitle() : npc->Name;
        chat.PSendSysMessage("Sage: %s template %s (#%u).", label, name.c_str(), id);
        if (quest && !player->CanTakeQuest(quest, false))
        {
            chat.SendSysMessage("Sage: this character does not currently qualify to take that quest.");
            return true;
        }
        if (item && ((item->Flags2 & ITEM_FLAGS_EXTRA_HORDE_ONLY && player->GetTeam() == ALLIANCE) ||
            (item->Flags2 & ITEM_FLAGS_EXTRA_ALLIANCE_ONLY && player->GetTeam() == HORDE) ||
            (!(item->AllowableClass & player->GetClassMask()) && item->Bonding == BIND_ON_ACQUIRE)))
        {
            chat.SendSysMessage("Sage: that item is restricted for this character.");
            return true;
        }

        // Cap grid work even if commands are sent faster than ordinary chat.
        auto const now = std::chrono::steady_clock::now();
        if (now >= _budgetReset)
        {
            _budgetReset = now + std::chrono::seconds(1);
            _remainingScans = 16;
        }
        if (!_remainingScans)
        {
            chat.SendSysMessage("Sage: nearby lookup is busy. Try again shortly.");
            return true;
        }
        --_remainingScans;

        constexpr float radius = 60.0f;
        auto matches = [&](Creature* creature)
        {
            if ((npc && creature->GetEntry() != id) || !creature->IsAlive() || !creature->GetSpawnId() ||
                !sObjectMgr->GetCreatureData(creature->GetSpawnId()) || !player->IsWithinDistInMap(creature, radius) ||
                !player->HaveAtClient(creature))
                return false;
            if (npc)
                return true;
            if (creature->IsHostileTo(player))
                return false;
            if (quest)
                return (creature->GetNpcFlags() & UNIT_NPC_FLAG_QUESTGIVER) && creature->hasQuest(id);
            if (!(creature->GetNpcFlags() & UNIT_NPC_FLAG_VENDOR))
                return false;
            VendorItemData const* list = creature->GetVendorItems();
            if (!list)
                return false;
            for (uint32 slot = 0; slot < list->GetItemCount(); ++slot)
            {
                VendorItem const* offer = list->GetItem(slot);
                if (offer && offer->Type == ITEM_VENDOR_TYPE_ITEM && offer->item == id)
                    return sConditionMgr->IsObjectMeetingVendorItemConditions(creature->GetEntry(), id, player, creature);
            }
            return false;
        };
        std::list<Creature*> sources;
        Trinity::CreatureListSearcher<decltype(matches)> searcher(player, sources, matches);
        player->GetMap()->VisitGrid(player->GetPositionX(), player->GetPositionY(), radius, searcher);
        sources.sort([&](Creature* a, Creature* b) { return player->GetExactDist(a) < player->GetExactDist(b); });
        if (sources.empty())
        {
            chat.SendSysMessage("Sage: no matching live source verified within 60 yards. This is not a realm-wide result.");
            return true;
        }

        unsigned shown = 0;
        for (Creature const* source : sources)
        {
            if (shown++ == 3)
                break;
            chat.PSendSysMessage("Sage: %s: %s (NPC #%u, spawn #%u), map %u, area %u, world X %.1f Y %.1f, %.0f yd away.",
                item ? "vendor list" : quest ? "creature quest starter" : "live NPC",
                source->GetName().c_str(), source->GetEntry(), source->GetSpawnId(), source->GetMapId(),
                source->GetAreaId(), source->GetPositionX(), source->GetPositionY(), player->GetExactDist(source));
        }
        chat.SendSysMessage(item ? "Sage: stock, purchase eligibility, and path not verified." : "Sage: path not verified.");
        return true;
    }

private:
    static size_t Slot(Kind kind) { return static_cast<size_t>(kind); }
    struct Index
    {
        uint64 revision = 0;
        std::array<NameIndex, 3> names;
    };
    bool _enabled = false;
    std::unique_ptr<Index> _index;
    std::chrono::steady_clock::time_point _budgetReset = {};
    unsigned _remainingScans = 0;
};
}

#endif
