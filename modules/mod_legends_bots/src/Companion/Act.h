#ifndef LOA_LEGENDS_COMPANION_ACT_H
#define LOA_LEGENDS_COMPANION_ACT_H

// Companion chat actions, pure parts (doc/Companion-Chat-Design.md, "Actions").
//
// While answering its owner, a companion may act on itself: list its bags, take another
// specialization, put an item on or take one off. The chat model only asks; the world checks
// and acts, or says why not. A specialization change, and wearing something weaker than what
// is worn, need the owner's yes in a later message first. No game headers, so
// contrib/playerbots/test_legends_companion_lookup.cpp can test them directly.

#include "Lookup.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace LegendsBots::Companion::Act
{
// A confirmation is good for this long after the companion asked.
constexpr int64_t ConfirmMs = 180000;

// What the companion asked its owner to confirm.
struct Asked
{
    std::string kind;   // "respec" or "equip"
    std::string target; // Lookup::Key of what it would switch to or put on
    uint64_t chat = 0;  // the chat row it asked in
    int64_t at = 0;     // steady clock, ms
};

// A confirmed request goes through only for the same thing, asked about in an earlier chat
// row (the owner has answered since), and not too long ago.
inline bool Confirms(std::optional<Asked> const& asked, std::string_view kind, std::string_view target, uint64_t chat, int64_t now)
{
    return asked && asked->kind == kind && asked->target == target && chat > asked->chat && now >= asked->at &&
        now - asked->at <= ConfirmMs;
}

// Words around a specialization's name that are not part of it.
inline bool SpecFiller(std::string const& word)
{
    static constexpr std::string_view fillers[] = {"spec", "specs", "specialization", "specialisation", "to", "into", "the", "a",
        "an", "talents", "build", "go", "be", "my", "your", "please", "respec", "switch", "change"};
    for (auto const filler : fillers)
        if (word == filler)
            return true;
    return false;
}

// The one name the words point to: every word (fillers aside) starts a word of the name, at
// least three letters of it ("prot", "resto", "ret", "disc", "bm"). Exact names win. Returns
// the index, -1 when nothing matches, -2 when several do.
inline int MatchName(std::vector<std::string> const& names, std::string_view query)
{
    std::vector<std::string> want;
    for (auto& word : Lookup::Words(query))
        if (!SpecFiller(word))
            want.push_back(std::move(word));
    if (want.empty())
        return -1;
    for (std::size_t i = 0; i < names.size(); ++i)
        if (Lookup::Words(names[i]) == want)
            return int(i);
    int found = -1;
    for (std::size_t i = 0; i < names.size(); ++i)
    {
        std::vector<std::string> const words = Lookup::Words(names[i]);
        bool all = true;
        for (auto const& part : want)
        {
            bool hit = false;
            for (auto const& word : words)
                hit = hit || (word.compare(0, part.size(), part) == 0 && (part.size() >= 3 || part.size() == word.size()));
            all = all && hit;
        }
        // Common short forms that are not prefixes.
        if (!all && want.size() == 1)
        {
            static constexpr std::pair<std::string_view, std::string_view> shorts[] = {{"bm", "beast mastery"}, {"mm", "marksmanship"},
                {"disc", "discipline"}, {"ww", "windwalker"}, {"mw", "mistweaver"}, {"bm", "brewmaster"}};
            for (auto const& [word, full] : shorts)
                all = all || (want[0] == word && Lookup::Key(names[i]) == full);
        }
        if (all)
        {
            if (found >= 0)
                return -2;
            found = int(i);
        }
    }
    return found;
}

// Same numbering as Roles::Role and SharedDefines Roles: 0 any, 1 healer, 2 damage, 3 tank.
inline int RoleWord(std::string_view query)
{
    std::string text;
    for (auto const& word : Lookup::Words(query))
        if (!SpecFiller(word))
            text += (text.empty() ? "" : " ") + word;
    if (text == "tank" || text == "tanking" || text == "tanky")
        return 3;
    if (text == "healer" || text == "heal" || text == "heals" || text == "healing")
        return 1;
    if (text == "damage" || text == "dps" || text == "damage dealer")
        return 2;
    return 0;
}

// Equipment slot (EQUIPMENT_SLOT_* numbering, head 0 to tabard 18) for words people use; -1
// when it is not a slot word. "ring" and "trinket" give the first of the two.
inline int SlotWord(std::string_view query)
{
    static constexpr std::pair<std::string_view, int> slots[] = {{"head", 0}, {"helm", 0}, {"helmet", 0}, {"hat", 0}, {"hood", 0},
        {"neck", 1}, {"necklace", 1}, {"amulet", 1}, {"shoulders", 2}, {"shoulder", 2}, {"shoulderpads", 2}, {"pauldrons", 2},
        {"shirt", 3}, {"chest", 4}, {"armor", 4}, {"armour", 4}, {"robe", 4}, {"tunic", 4}, {"waist", 5}, {"belt", 5}, {"legs", 6},
        {"pants", 6}, {"leggings", 6}, {"trousers", 6}, {"feet", 7}, {"boots", 7}, {"shoes", 7}, {"wrists", 8}, {"wrist", 8},
        {"bracers", 8}, {"hands", 9}, {"gloves", 9}, {"gauntlets", 9}, {"ring", 10}, {"trinket", 12}, {"back", 14}, {"cloak", 14},
        {"cape", 14}, {"main hand", 15}, {"weapon", 15}, {"mainhand", 15}, {"off hand", 16}, {"offhand", 16}, {"shield", 16},
        {"ranged", 17}, {"tabard", 18}};
    std::string text;
    for (auto const& word : Lookup::Words(query))
        if (word != "your" && word != "my" && word != "the" && word != "slot")
            text += (text.empty() ? "" : " ") + word;
    for (auto const& [word, slot] : slots)
        if (text == word)
            return slot;
    return -1;
}

// Bows, guns and crossbows (weapon subclasses 2, 3, 18) are hunters' weapons in Mists of Pandaria; the
// core still lets warriors and rogues equip them from old weapon skills, but they are of no use to them.
inline bool HunterWeapon(unsigned itemClass, unsigned subClass)
{
    return itemClass == 2 && (subClass == 2 || subClass == 3 || subClass == 18);
}

inline bool UselessWeapon(unsigned playerClass, unsigned itemClass, unsigned subClass)
{
    return playerClass != 3 && HunterWeapon(itemClass, subClass);
}

// What to sell: junk (grey items), spare gear (also junk; gear no specialization of the companion
// would wear, or cannot use), or the item named. Repairs and sales happen only at a vendor close by.
enum class Sell { Junk, Spare, Named };

inline Sell SellWhat(std::string_view query)
{
    std::string text;
    for (auto const& word : Lookup::Words(query))
        if (word != "the" && word != "your" && word != "my" && word != "all" && word != "of" && word != "stuff" && word != "items" &&
            word != "things" && word != "sell" && word != "that")
            text += (text.empty() ? "" : " ") + word;
    static constexpr std::string_view junk[] = {"", "junk", "gray", "grey", "grays", "greys", "trash", "vendor trash", "rubbish",
        "poor", "gray junk", "grey junk"};
    for (auto const word : junk)
        if (text == word)
            return Sell::Junk;
    if (text == "gear" || text == "bags" || text == "clean up" || text == "clean up bags" || text == "old gear")
        return Sell::Spare;
    for (auto const& word : Lookup::Words(text))
        for (std::string_view const spare : {"spare", "spares", "extra", "extras", "unneeded", "unused", "everything", "need",
            "needed", "useless"})
            if (word == spare)
                return Sell::Spare;
    return Sell::Named;
}

// Within this many yards a companion walks to a vendor to sell or repair.
constexpr float VendorReach = 40.0f;
// An errand to a vendor gives up after this long.
constexpr int64_t ErrandMs = 20000;
// The companion tells how an errand went no sooner than this after it set out (after its chat answer).
constexpr int64_t ReportMs = 7000;

// Errands of its own (LegendsBots.CompanionErrands): passing a vendor within VendorReach while its owner
// stands still nearby, it sells its junk and spare gear and repairs, without asking, and says so after.
namespace Tend
{
constexpr int64_t CheckMs = 2000;       // how often it looks around
constexpr int64_t StillMs = 3000;       // the owner has stood still this long (not just passing through)
constexpr float OwnerYards = 25.0f;     // and is this close
constexpr int64_t AfterMs = 15000;      // between its own errands
constexpr int64_t FailedMs = 300000;    // after one that came to nothing
constexpr unsigned RepairBelow = 75;    // repairs when a worn item is below this percent
constexpr unsigned FullSlots = 2;       // mentions full bags at this many free slots or fewer
constexpr unsigned BadlyWorn = 25;      // mentions worn gear at or below this percent
constexpr int64_t MentionMs = 1800000;  // says each of those at most this often

struct State
{
    bool settled = false;        // both alive, out of combat, in the world, not flying or teleporting
    bool instance = false;       // in a dungeon, raid, battleground or scenario
    bool guiding = false;        // a Guide walk is on
    bool busy = false;           // an errand is already on
    int64_t ownerStillMs = 0;
    float ownerYards = 0.0f;
    unsigned toSell = 0;         // junk and spare gear it carries
    unsigned worstPercent = 100; // the most worn item it wears
    bool vendor = false;         // a merchant within reach
    bool smith = false;          // a repairer within reach
};

enum class Go { None, Sell, Repair };

inline Go Next(State const& s)
{
    if (!s.settled || s.instance || s.guiding || s.busy || s.ownerStillMs < StillMs || s.ownerYards > OwnerYards)
        return Go::None;
    if (s.toSell && s.vendor)
        return Go::Sell;
    if (s.worstPercent < RepairBelow && s.smith)
        return Go::Repair;
    return Go::None;
}

// With no vendor at hand: mention full bags or badly worn gear (at most every MentionMs each).
enum class Say { None, Bags, Worn };

inline Say Mention(State const& s, unsigned freeSlots, int64_t sinceBags, int64_t sinceWorn)
{
    if (!s.settled || s.busy)
        return Say::None;
    if (freeSlots <= FullSlots && !(s.toSell && s.vendor) && sinceBags >= MentionMs)
        return Say::Bags;
    if (s.worstPercent <= BadlyWorn && !s.smith && sinceWorn >= MentionMs)
        return Say::Worn;
    return Say::None;
}
}

// Why an item cannot be worn, from the core's InventoryResult (Item.h), as the companion says it.
inline std::string EquipReason(unsigned code, unsigned requiredLevel = 0)
{
    switch (code)
    {
        case 1: return requiredLevel ? "You must reach level " + std::to_string(requiredLevel) + " to use it." :
            "You are not high enough level to use it.";
        case 2: case 8: return "You are not trained to use that kind of armour or weapon.";
        case 10: case 11: return "Your class can never use it.";
        case 3: case 9: case 12: case 18: return "It does not fit any slot you can use.";
        case 13: return "Not with a two-handed weapon in your hands.";
        case 14: return "You cannot fight with a weapon in each hand.";
        case 20: return "It is not something you can wear.";
        case 4: case 50: case 53: case 56: case 62: case 74: return "Your bags are full.";
        case 37: return "Not while stunned.";
        case 38: return "Not while dead.";
        case 39: case 58: return "Not right now.";
        case 60: return "Not while fighting.";
        case 61: return "Not while disarmed.";
        case 63: case 64: return "You lack the standing it needs.";
        case 67: case 89: return "You can wear only one of those.";
        case 86: return "You are too high level to use it.";
        case 88: return "It needs a talent you do not have.";
        case 90: return "Not in this form.";
        default: return "It cannot be worn right now.";
    }
}
}

#endif
